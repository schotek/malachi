// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The windows of the accounts beside the main one: the account assistant
// (qml/WizardWindow.qml over core/accountwizard.h) and Preferences
// (qml/PreferencesWindow.qml over core/preferencesmodel.h) of stage Q3, and
// of stage Q4b the Jira account assistant (qml/JiraWizardWindow.qml over
// core/jirawizardflow.h) and the settings of a Jira account
// (qml/JiraAccountWindow.qml over core/jiraaccountcontroller.h), and of
// stage Q4c the dialog of an AI provider account (qml/AiAccountWindow.qml
// over core/aiaccount.h), of part 4c of the Assistant the ChatGPT dialog
// (qml/ChatGptWindow.qml over the Assistant's `chatgpt`), and of Q4f the
// Signature Details dialog (qml/SignatureWindow.qml over signed mail's
// `details`). Each is
// one top-level window at a time, made in the main window's engine as the
// compose windows are (composemanager.h): asking for it again raises the
// one that is open.
//
// No rule about accounts or preferences is here. The hosts hold the core's
// objects for as long as their window is open, give the window the toast
// and the question a surface shows (qml/Toast.qml, the removal question),
// and route what one window asks of another (Preferences → Edit account →
// the assistant) through MailApp.
#pragma once

#include "core/accountspage.h"
#include "core/aiaccount.h"
#include "core/accountwizard.h"
#include "core/daemonprefs.h"
#include "core/jiraaccountcontroller.h"
#include "core/jirawizardflow.h"
#include "core/mcpsetup.h"
#include "core/preferencesmodel.h"

#include "keytable.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <memory>

class QQmlEngine;
class QQuickWindow;

namespace malachi {
class Catalog;
class RpcClient;
class Settings;
} // namespace malachi

// What both windows share: the window itself, the toast, the keys.
class WindowHost : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString toastText READ toastText NOTIFY toastChanged)
    Q_PROPERTY(QString toastButton READ noText CONSTANT)

public:
    WindowHost(const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~WindowHost() override;

    void setEngine(QQmlEngine *engine) { m_engine = engine; }
    QQuickWindow *window() const { return m_window; }
    bool isOpen() const { return m_window != nullptr; }
    // Shows, raises and activates the window (on Wayland the compositor
    // decides whether it takes the keyboard).
    void present();

    QString toastText() const { return m_toastText; }
    QString noText() const { return QString(); }
    Q_INVOKABLE void dismissToast();
    Q_INVOKABLE void toastAction() { dismissToast(); }
    Q_INVOKABLE void showToast(const QString &text);

    // The key of a hint, by the table's id.
    Q_INVOKABLE QString keyOf(const QString &id) const;

signals:
    void toastChanged();

protected:
    // Makes the window of `qml` with this object as its property `name`.
    bool makeWindow(const char *qml, const char *name);
    // The window goes (deleted later); idempotent.
    void dropWindow();
    // A sheet of one section: [{title, keys: [{keys, action}]}].
    QVariantList sheet(keytable::Section section, const QString &title) const;

    const malachi::Catalog *m_catalog;
    QPointer<QQmlEngine> m_engine;
    QPointer<QQuickWindow> m_window;

private:
    QString m_toastText;
    QTimer m_toastTimer;
};

// The account assistant's window. One assistant at a time: a second
// request while one is open raises it and is otherwise dropped.
class WizardHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(malachi::AccountWizard *wizard READ wizard NOTIFY wizardChanged)
    // Whether GNOME Online Accounts can be opened on this desktop: its
    // panel (gnome-control-center) is installed.
    Q_PROPERTY(bool onlineAccountsAvailable READ onlineAccountsAvailable CONSTANT)

public:
    struct Wiring {
        malachi::RpcClient *client = nullptr;
        const malachi::Catalog *catalog = nullptr;
        // Opens a URL in the browser (only https reaches it: the wizard
        // checks). Required.
        std::function<bool(const QUrl &)> open;
        // Opens Online Accounts; false when it could not.
        std::function<bool()> onlineAccounts;
        bool onlineAccountsAvailable = false;
        std::function<QLocale()> locale;
        std::function<QDateTime()> clock;
        // Tests: shorter budgets of the calls.
        std::optional<malachi::AccountWizard::Timeouts> timeouts;
    };

    explicit WizardHost(const Wiring &wiring, QObject *parent = nullptr);
    ~WizardHost() override;

    malachi::AccountWizard *wizard() const { return m_wizard.get(); }
    bool onlineAccountsAvailable() const { return m_wiring.onlineAccountsAvailable; }

    // "Add Account". False when an assistant was open already (it is
    // raised) or no window could be made.
    bool startNew();
    // The account's settings.
    bool startEdit(const malachi::Account &account);
    // Signing in again (the daemon's browser sign-in, else the settings).
    bool startSignIn(const malachi::Account &account);
    // The settings asking for the password: authRequired or authFailed.
    bool startPassword(const malachi::Account &account, malachi::ErrorCode reason);

    // Enter: the page's main action. On the Online Accounts page it checks
    // again; on the Done page it closes; with the certificate question
    // open it cancels the question (its default answer, as in GTK).
    Q_INVOKABLE void goOn();
    // Ctrl+Enter with the certificate question open: trust it.
    Q_INVOKABLE void trustCertificate();
    // Escape: the question goes, else a page back, else the sign-in in
    // the browser is cancelled, else the assistant closes.
    Q_INVOKABLE void goBack();
    // The window is closed by the desktop: the assistant is cancelled.
    Q_INVOKABLE void closing();
    // Ctrl+T: the first endpoint whose certificate was refused.
    Q_INVOKABLE void trustRefused();
    // Ctrl+Shift+K: the first pinned certificate is forgotten.
    Q_INVOKABLE void forgetPinned();
    // Ctrl+O: the browser again, or Online Accounts.
    Q_INVOKABLE void openOutside();
    // Ctrl+Shift+O: the other way (the browser instead of Online
    // Accounts, an app password instead of the browser).
    Q_INVOKABLE void otherWay();

    // The picker's rows: the accounts signed in on this computer, and the
    // services to sync with Mail Only last.
    Q_INVOKABLE QVariantList linkedItems() const;
    Q_INVOKABLE QVariantList serviceItems() const;
    Q_INVOKABLE void pickService(const QString &id);
    Q_INVOKABLE QVariantList helpSections() const;

signals:
    void wizardChanged();
    // An account was added or saved; its id.
    void finished(const QString &accountId);

private:
    bool begin(const std::function<void(malachi::AccountWizard *)> &start);
    void end();

    Wiring m_wiring;
    std::unique_ptr<malachi::AccountWizard> m_wizard;
};

// The Preferences window, its rows (PreferencesModel) and the objects they
// read (DaemonPreferences, AccountsPage), all made when it opens and gone
// when it closes, as GTK's preferences dialog is.
class PreferencesHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(malachi::PreferencesModel *prefs READ prefs NOTIFY prefsChanged)
    // The question of removing an account (accountspage::removeQuestion);
    // `removeData` is its check box, on by default.
    Q_PROPERTY(bool removeOpen READ removeOpen NOTIFY removeChanged)
    Q_PROPERTY(QString removeHeading READ removeHeading NOTIFY removeChanged)
    Q_PROPERTY(QString removeBody READ removeBody NOTIFY removeChanged)
    Q_PROPERTY(QString removeConfirm READ removeConfirm NOTIFY removeChanged)
    Q_PROPERTY(QString removeCheck READ removeCheck NOTIFY removeChanged)
    Q_PROPERTY(bool removeData READ removeData NOTIFY removeChanged)

public:
    // `mcp`: the bridge of Integrations → MCP (its runner, in the tests a
    // fake one).
    PreferencesHost(malachi::RpcClient *client, malachi::Settings *settings, const malachi::Catalog *catalog,
                    const malachi::McpSetup::Options &mcp = {}, QObject *parent = nullptr);
    ~PreferencesHost() override;

    malachi::PreferencesModel *prefs() const { return m_model.get(); }

    // Opens the window (raises it when open) on a page, by its id
    // ("general", "messageList", "accounts", "integrations", "calendar",
    // "security", "ai");
    // empty keeps the page.
    bool open(const QString &page = QString());

    bool removeOpen() const { return !m_removeId.isEmpty(); }
    QString removeHeading() const { return m_question.heading; }
    QString removeBody() const { return m_question.body; }
    QString removeConfirm() const { return m_question.confirm; }
    QString removeCheck() const { return m_question.check; }
    bool removeData() const { return m_removeData; }

    // Delete on a row: an account asks first, a known sender goes, a
    // proposal of the AI page is dismissed, an OpenPGP key's Remove Key…
    // and a rule's Remove Rule ask first (signed mail's and the rules'
    // questions), ChatGPT's row on Integrations asks "Disconnect
    // ChatGPT?" (the question above, without its check box) and then
    // disconnects.
    Q_INVOKABLE void removeRow(const QString &rowId);
    Q_INVOKABLE void toggleRemoveData();
    Q_INVOKABLE void confirmRemove();
    Q_INVOKABLE void cancelRemove();
    // Shift+E on an account's row: paused or resumed.
    Q_INVOKABLE void toggleEnabled(const QString &rowId);
    // Ctrl+Up / Ctrl+Down on an account's row; Ctrl or Alt with Up and
    // Down on a rule's.
    Q_INVOKABLE void moveRow(const QString &rowId, int delta);
    Q_INVOKABLE void closing();
    Q_INVOKABLE QVariantList helpSections() const;

signals:
    void prefsChanged();
    void removeChanged();
    void editRequested(const QString &accountId);
    void addRequested();
    void addJiraRequested();
    void addAiRequested(const QString &provider);
    void signInRequested(const QString &accountId);

private:
    void end();

    malachi::RpcClient *m_client;
    malachi::Settings *m_settings;
    malachi::McpSetup::Options m_mcpOptions;
    std::unique_ptr<malachi::McpSetup> m_mcp;
    std::unique_ptr<malachi::DaemonPreferences> m_daemon;
    std::unique_ptr<malachi::AccountsPage> m_accounts;
    std::unique_ptr<malachi::PreferencesModel> m_model;

    QString m_removeId;
    // The question is ChatGPT's Disconnect (m_removeId its row's id).
    bool m_removeChatGPT = false;
    malachi::accountspage::RemoveQuestion m_question;
    bool m_removeData = true;
};

// The Jira account assistant's window (GTK accountwizard.JiraWizard):
// adding a Jira account, or replacing the token of one (its edit mode).
// One at a time, as the mail assistant: a second request while one is
// open raises it and is otherwise dropped.
class JiraWizardHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(malachi::JiraWizardFlow *flow READ flow NOTIFY flowChanged)

public:
    struct Wiring {
        malachi::RpcClient *client = nullptr;
        const malachi::Catalog *catalog = nullptr;
        // Opens "Create API Token…" in the browser (the flow lets only an
        // https address through). Required.
        std::function<bool(const QUrl &)> open;
        // Tests: shorter budgets of the calls.
        std::optional<malachi::JiraWizardFlow::Timeouts> timeouts;
    };

    explicit JiraWizardHost(const Wiring &wiring, QObject *parent = nullptr);
    ~JiraWizardHost() override;

    malachi::JiraWizardFlow *flow() const { return m_flow.get(); }
    // The account whose token the open assistant replaces; empty when it
    // adds one or none is open.
    QString editedAccount() const { return m_edited; }

    // "Add Jira Account…". False when an assistant was open already (it is
    // raised) or no window could be made.
    bool startNew();
    // The account's token (jiraEditor Token): reason is the sign-in
    // problem that led here (authRequired, authFailed), 0 from "Replace
    // Token…".
    bool startEdit(const malachi::Account &account, malachi::ErrorCode reason = malachi::ErrorCode(0));

    // Enter: the page's button (Next, Save, Add Account).
    Q_INVOKABLE void goOn();
    // Escape: a page back, else the assistant closes.
    Q_INVOKABLE void goBack();
    // The window is closed by the desktop.
    Q_INVOKABLE void closing();
    // Ctrl+O: "Create API Token…" (Jira Cloud only).
    Q_INVOKABLE void openTokenHelp();

signals:
    void flowChanged();
    // account.add or account.update succeeded: the account and the
    // configuration it was stored with; editing when a token was replaced.
    void finished(const QString &accountId, const QString &email, bool editing);

private:
    bool begin(const std::function<void(malachi::JiraWizardFlow *)> &start, const QString &edited);
    void end();

    Wiring m_wiring;
    std::unique_ptr<malachi::JiraWizardFlow> m_flow;
    QString m_edited;
};

// The settings of a Jira account (GTK jiraaccount.Dialog), one window at a
// time. "Replace Token…" opens the Jira assistant in its edit mode over
// it, and the settings list the spaces again once the token is stored.
class JiraAccountHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(malachi::JiraAccountController *settings READ settings NOTIFY settingsChanged)

public:
    // `wizard` is the one assistant of the application; both outlive the
    // window.
    JiraAccountHost(malachi::RpcClient *client, const malachi::Catalog *catalog, JiraWizardHost *wizard,
                    QObject *parent = nullptr);
    ~JiraAccountHost() override;

    malachi::JiraAccountController *settings() const { return m_controller.get(); }

    // The settings of the account. False when settings were open already
    // (they are raised) or no window could be made.
    bool open(const malachi::Account &account);

    // Enter outside the field of a list: Save (the controller's submit,
    // which adds what is still typed in a list first).
    Q_INVOKABLE void save();
    // Escape, or the window closed by the desktop: nothing is stored.
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void closing() { dismiss(); }

signals:
    void settingsChanged();
    // The settings were stored (account.update): the account and its
    // address.
    void saved(const QString &accountId, const QString &email);

private:
    void end();

    malachi::RpcClient *m_client;
    JiraWizardHost *m_wizard;
    std::unique_ptr<malachi::JiraAccountController> m_controller;
};

// The ChatGPT (Codex) dialog (GTK chatgpt_integration.go,
// chatgpt_integration.blp): opened from Preferences → Integrations, one
// window at a time (asked again, it is raised). Its rows and buttons are
// the Assistant's (assistantbridge.h `chatgpt` and its chatgpt* actions,
// gobridge/chatgpt.go); this host holds only the window and its toast,
// and says when the window went (closed: the Assistant's chatgptClose).
class ChatGptHost : public WindowHost {
    Q_OBJECT

public:
    explicit ChatGptHost(const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~ChatGptHost() override;

    // Makes the window, or raises the open one (false then, or when no
    // window could be made).
    bool open();

    // Escape, or the window closed by the desktop.
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void closing() { dismiss(); }
    // Choose…'s file as a path (the file dialog gives a URL).
    Q_INVOKABLE QString localPath(const QUrl &url) const { return url.toLocalFile(); }

signals:
    void closed();
};

// The Signature Details dialog (GTK signature_details.go, an adw.Dialog
// over the window whose badge was clicked): qml/SignatureWindow.qml over
// signed mail's `details` (signaturebridge.h), one window at a time; a
// badge clicked while it is open shows its own verdict in it and raises it.
class SignatureDetailsHost : public WindowHost {
    Q_OBJECT

public:
    explicit SignatureDetailsHost(const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~SignatureDetailsHost() override;

    // Makes the window, or raises the open one.
    bool open();
    // The dialog closed elsewhere (its state's open went false): the
    // window goes without a word.
    void drop() { dropWindow(); }

    // Escape, Close, or the window closed by the desktop.
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void closing() { dismiss(); }

signals:
    void closed();
};

// The rule editor's window (GTK rules_editor.go, an Adw.Dialog): the
// state is the rules bridge's (`rules` in QML, rulesbridge.h), the window
// only draws it and sends its edits back. One at a time, as the bridge
// keeps one editor.
class RuleEditorHost : public WindowHost {
    Q_OBJECT

public:
    explicit RuleEditorHost(const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~RuleEditorHost() override;

    // Makes the window, or raises the open one.
    bool open();
    // The editor closed elsewhere (saved, or its page went): the window
    // goes without a word.
    void drop() { dropWindow(); }

    // Escape, Cancel, or the window closed by the desktop.
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void closing() { dismiss(); }

signals:
    void closed();
};

// The Contacts window (GTK contacts_window.go, an Adw.ApplicationWindow):
// the state is the Contacts bridge's (`contacts` in QML,
// contactsbridge.h), the window only draws it and sends its actions back.
// One at a time, as the bridge keeps one window; it goes when the bridge
// says it closed (a close asks first while the form has changes).
class ContactsWindowHost : public WindowHost {
    Q_OBJECT

public:
    explicit ContactsWindowHost(const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~ContactsWindowHost() override;

    // Makes the window, or raises the open one.
    bool open();
    // The window goes without a word (the bridge closed it).
    Q_INVOKABLE void drop() { dropWindow(); }

    // The window's sheet of keys (keytable Section::Contacts).
    Q_INVOKABLE QVariantList helpSections() const;
};

// The dialog of an AI provider account (GTK aiaccount, Preferences →
// Integrations → Add… of a provider, or Edit… of its row), one window at
// a time: a second request while one is open raises it.
class AiAccountHost : public WindowHost {
    Q_OBJECT
    Q_PROPERTY(malachi::AiAccountController *account READ account NOTIFY accountChanged)

public:
    AiAccountHost(malachi::RpcClient *client, const malachi::Catalog *catalog, QObject *parent = nullptr);
    ~AiAccountHost() override;

    malachi::AiAccountController *account() const { return m_controller.get(); }
    // Tests: shorter budgets of the calls.
    void setTimeouts(const malachi::AiAccountController::Timeouts &t) { m_timeouts = t; }

    // Add… of a provider ("anthropic", "openai", "openaiCompatible").
    bool openNew(const QString &provider);
    // The account's settings; replaceKey opens its key field (a refused
    // or missing key, GTK's signInAgain).
    bool openEdit(const malachi::Account &account, bool replaceKey = false);

    // Enter: Test, then Add Account or Save.
    Q_INVOKABLE void goOn();
    // Escape, or the window closed by the desktop: nothing is stored.
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void closing() { dismiss(); }

signals:
    void accountChanged();
    // Stored: the account, its name, whether it existed.
    void saved(const QString &accountId, const QString &name, bool editing);

private:
    bool begin(std::unique_ptr<malachi::AiAccountController> controller);
    void end();

    malachi::RpcClient *m_client;
    std::unique_ptr<malachi::AiAccountController> m_controller;
    malachi::AiAccountController::Timeouts m_timeouts;
};
