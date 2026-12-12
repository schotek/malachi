// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "accountwindows.h"

#include "translator.h"

#include "core/catalog.h"
#include "core/rpcclient.h"
#include "core/settings.h"

#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QtQml/qqml.h>

using namespace malachi;

namespace {
constexpr int ToastMs = 5000;
} // namespace

// --- WindowHost ----------------------------------------------------------------

WindowHost::WindowHost(const Catalog *catalog, QObject *parent) : QObject(parent), m_catalog(catalog) {
    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, &WindowHost::dismissToast);
}

WindowHost::~WindowHost() {
    if (m_window)
        delete m_window.data();
}

void WindowHost::present() {
    if (!m_window)
        return;
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}

void WindowHost::dismissToast() {
    m_toastTimer.stop();
    if (m_toastText.isEmpty())
        return;
    m_toastText.clear();
    emit toastChanged();
}

void WindowHost::showToast(const QString &text) {
    if (text.isEmpty())
        return;
    m_toastText = text;
    m_toastTimer.start(ToastMs);
    emit toastChanged();
}

QString WindowHost::keyOf(const QString &id) const {
    return keytable::hint(id.toLatin1().constData());
}

bool WindowHost::makeWindow(const char *qml, const char *name) {
    if (m_window)
        return true;
    if (!m_engine)
        return false;
    QQmlComponent component(m_engine, QUrl(QStringLiteral("qrc:/qml/") + QLatin1String(qml)));
    QObject *made = component.createWithInitialProperties({{QLatin1String(name), QVariant::fromValue<QObject *>(this)}},
                                                          m_engine->rootContext());
    auto *window = qobject_cast<QQuickWindow *>(made);
    if (!window) {
        qWarning("malachi.app: the window %s could not be made: %s", qml, qPrintable(component.errorString()));
        delete made;
        return false;
    }
    QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
    window->setObjectName(QLatin1String(name) + QStringLiteral("Window"));
    m_window = window;
    present();
    return true;
}

void WindowHost::dropWindow() {
    dismissToast();
    if (!m_window)
        return;
    QQuickWindow *w = m_window;
    m_window.clear();
    w->hide();
    w->deleteLater();
}

QVariantList WindowHost::sheet(keytable::Section section, const QString &title) const {
    QVariantList keys;
    for (const keytable::Entry &e : keytable::entries()) {
        if (e.section != section || !e.inSheet)
            continue;
        const QString action = e.label == keytable::Label::Msgid ? Translator::plain(m_catalog->t(QString::fromUtf8(e.text)))
                                                                 : QString::fromUtf8(e.text);
        keys.append(QVariantMap{{QStringLiteral("keys"), QString::fromUtf8(e.shown)}, {QStringLiteral("action"), action}});
    }
    return {QVariantMap{{QStringLiteral("title"), title}, {QStringLiteral("keys"), keys}}};
}

// --- WizardHost ----------------------------------------------------------------

WizardHost::WizardHost(const Wiring &wiring, QObject *parent) : WindowHost(wiring.catalog, parent), m_wiring(wiring) {}

WizardHost::~WizardHost() {
    // The window binds to the assistant: it goes first. The assistant
    // cancels a sign-in the daemon holds for it.
    if (m_window)
        delete m_window.data();
    m_wizard.reset();
}

bool WizardHost::begin(const std::function<void(AccountWizard *)> &start) {
    if (m_wizard) {
        present();
        return false;
    }
    if (!m_engine || !m_wiring.client)
        return false;
    m_wizard = std::make_unique<AccountWizard>(m_wiring.client, m_wiring.catalog);
    AccountWizard *w = m_wizard.get();
    w->setUrlOpener(m_wiring.open);
    if (m_wiring.onlineAccounts)
        w->setOnlineAccountsLauncher(m_wiring.onlineAccounts);
    if (m_wiring.locale)
        w->setLocale(m_wiring.locale());
    if (m_wiring.clock)
        w->setClock(m_wiring.clock);
    if (m_wiring.timeouts)
        w->setTimeouts(*m_wiring.timeouts);
    connect(w, &AccountWizard::toast, this, &WindowHost::showToast);
    connect(w, &AccountWizard::finished, this, &WizardHost::finished);
    // Queued: the wizard emits from inside its own calls.
    connect(w, &AccountWizard::closed, this, &WizardHost::end, Qt::QueuedConnection);
    start(w);
    emit wizardChanged();
    if (!makeWindow("WizardWindow.qml", "host")) {
        m_wizard.reset();
        emit wizardChanged();
        return false;
    }
    return true;
}

void WizardHost::end() {
    dropWindow();
    if (m_wizard) {
        // Deleted after the window, which binds to it.
        // No wizardChanged: the window keeps its pointer until it goes.
        m_wizard.release()->deleteLater();
    }
}

bool WizardHost::startNew() {
    return begin([](AccountWizard *w) { w->startNew(); });
}

bool WizardHost::startEdit(const Account &account) {
    return begin([account](AccountWizard *w) { w->startEdit(account); });
}

bool WizardHost::startSignIn(const Account &account) {
    return begin([account](AccountWizard *w) { w->startSignIn(account); });
}

bool WizardHost::startPassword(const Account &account, ErrorCode reason) {
    return begin([account, reason](AccountWizard *w) {
        w->startEdit(account);
        w->requestPassword(reason);
    });
}

void WizardHost::goOn() {
    AccountWizard *w = m_wizard.get();
    if (!w)
        return;
    // Enter answers the certificate question with Cancel, its default
    // answer (widget.ConfirmDestructiveExtra); trusting has a key of its
    // own (trustCertificate).
    if (w->trustQuestionOpen()) {
        w->cancelTrust();
        return;
    }
    switch (w->page()) {
    case AccountWizard::Page::Done:
        w->cancel(); // closes; the account stays
        return;
    case AccountWizard::Page::OnlineAccounts:
        w->recheckOnlineAccounts();
        return;
    case AccountWizard::Page::SignInUnavailable:
        if (w->appPasswordOffered())
            w->useAppPassword();
        return;
    default:
        w->next();
        return;
    }
}

void WizardHost::trustCertificate() {
    AccountWizard *w = m_wizard.get();
    if (w && w->trustQuestionOpen())
        w->trustCertificate();
}

void WizardHost::goBack() {
    AccountWizard *w = m_wizard.get();
    if (!w)
        return;
    if (w->trustQuestionOpen()) {
        w->cancelTrust();
        return;
    }
    if (w->page() == AccountWizard::Page::SignInWaiting && !w->canGoBack()) {
        w->cancelSignIn();
        return;
    }
    if (w->canGoBack()) {
        w->back();
        return;
    }
    w->cancel();
}

void WizardHost::closing() {
    if (m_wizard)
        m_wizard->cancel();
}

void WizardHost::trustRefused() {
    AccountWizard *w = m_wizard.get();
    if (!w || w->page() != AccountWizard::Page::Results)
        return;
    if (w->imap()->trustOffered())
        w->askTrust(0);
    else if (w->smtp()->trustOffered())
        w->askTrust(1);
}

void WizardHost::forgetPinned() {
    AccountWizard *w = m_wizard.get();
    if (!w || w->page() != AccountWizard::Page::Servers)
        return;
    if (w->imap()->pinVisible())
        w->forgetCertificate(0);
    else if (w->smtp()->pinVisible())
        w->forgetCertificate(1);
}

void WizardHost::openOutside() {
    AccountWizard *w = m_wizard.get();
    if (!w)
        return;
    switch (w->page()) {
    case AccountWizard::Page::OnlineAccounts:
        if (m_wiring.onlineAccountsAvailable)
            w->openOnlineAccounts();
        return;
    case AccountWizard::Page::SignInWaiting:
        w->openBrowser();
        return;
    default:
        return;
    }
}

void WizardHost::otherWay() {
    AccountWizard *w = m_wizard.get();
    if (!w)
        return;
    switch (w->page()) {
    case AccountWizard::Page::OnlineAccounts:
        if (w->browserInsteadOffered())
            w->useBrowserInstead();
        return;
    case AccountWizard::Page::SignIn:
    case AccountWizard::Page::SignInUnavailable:
        if (w->appPasswordOffered())
            w->useAppPassword();
        return;
    default:
        return;
    }
}

QVariantList WizardHost::linkedItems() const {
    QVariantList out;
    if (!m_wizard)
        return out;
    const QVariantList linked = m_wizard->linkedAccounts();
    for (int i = 0; i < linked.size(); ++i) {
        const QVariantMap a = linked.at(i).toMap();
        QString label = a.value(QStringLiteral("title")).toString();
        const QString email = a.value(QStringLiteral("email")).toString();
        if (!email.isEmpty() && email != label)
            label += QStringLiteral("  ·  ") + email;
        if (a.value(QStringLiteral("configured")).toBool())
            label += QStringLiteral("  ·  ") + Translator::plain(a.value(QStringLiteral("label")).toString());
        out.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                               {QStringLiteral("label"), label},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("enabled"), !a.value(QStringLiteral("configured")).toBool()},
                               {QStringLiteral("section"), false}});
    }
    return out;
}

QVariantList WizardHost::serviceItems() const {
    QVariantList out;
    if (!m_wizard || !m_wizard->servicesShown())
        return out;
    const QVariantList services = m_wizard->services();
    for (int i = 0; i < services.size(); ++i) {
        const QVariantMap s = services.at(i).toMap();
        out.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                               {QStringLiteral("label"), (s.value(QStringLiteral("on")).toBool() ? QStringLiteral("[x] ")
                                                                                                 : QStringLiteral("[ ] ")) +
                                                             s.value(QStringLiteral("title")).toString()},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("section"), false}});
    }
    const QString mailOnly = m_wizard->mailOnlyLabel();
    if (!mailOnly.isEmpty())
        out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("mailOnly")},
                               {QStringLiteral("label"), Translator::plain(mailOnly)},
                               {QStringLiteral("depth"), 0},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("section"), true}});
    return out;
}

void WizardHost::pickService(const QString &id) {
    if (!m_wizard)
        return;
    if (id == QLatin1String("mailOnly")) {
        m_wizard->mailOnly();
        return;
    }
    bool ok = false;
    const int i = id.toInt(&ok);
    const QVariantList services = m_wizard->services();
    if (!ok || i < 0 || i >= services.size())
        return;
    m_wizard->setServiceOn(i, !services.at(i).toMap().value(QStringLiteral("on")).toBool());
}

QVariantList WizardHost::helpSections() const {
    return sheet(keytable::Section::Wizard, m_wizard ? m_wizard->title() : m_catalog->t(QStringLiteral("Add Account")));
}

// --- PreferencesHost -------------------------------------------------------------

PreferencesHost::PreferencesHost(RpcClient *client, Settings *settings, const Catalog *catalog,
                                 const McpSetup::Options &mcp, QObject *parent)
    : WindowHost(catalog, parent), m_client(client), m_settings(settings), m_mcpOptions(mcp) {}

PreferencesHost::~PreferencesHost() {
    // The window binds to the model: it goes first.
    if (m_window)
        delete m_window.data();
}

bool PreferencesHost::open(const QString &page) {
    if (!m_model) {
        if (!m_engine || !m_client)
            return false;
        m_daemon = std::make_unique<DaemonPreferences>(m_client, m_catalog);
        m_accounts = std::make_unique<AccountsPage>(m_client, m_catalog);
        m_mcp = std::make_unique<McpSetup>(m_mcpOptions, m_catalog);
        m_model = std::make_unique<PreferencesModel>(m_settings, m_daemon.get(), m_accounts.get(), m_catalog,
                                                     m_mcp.get());
        connect(m_mcp.get(), &McpSetup::toast, this, &WindowHost::showToast);
        connect(m_daemon.get(), &DaemonPreferences::failed, this, &WindowHost::showToast);
        connect(m_accounts.get(), &AccountsPage::failed, this, &WindowHost::showToast);
        connect(m_accounts.get(), &AccountsPage::editRequested, this, &PreferencesHost::editRequested);
        connect(m_accounts.get(), &AccountsPage::addRequested, this, &PreferencesHost::addRequested);
        connect(m_accounts.get(), &AccountsPage::addJiraRequested, this, &PreferencesHost::addJiraRequested);
        connect(m_accounts.get(), &AccountsPage::addAiRequested, this, &PreferencesHost::addAiRequested);
        connect(m_accounts.get(), &AccountsPage::signInRequested, this, &PreferencesHost::signInRequested);
        emit prefsChanged();
    }
    if (!page.isEmpty()) {
        const int i = int(m_model->pageIds().indexOf(page));
        if (i >= 0)
            m_model->setCurrentPage(i);
    }
    if (m_window) {
        present();
        return true;
    }
    if (!makeWindow("PreferencesWindow.qml", "host")) {
        end();
        return false;
    }
    m_model->setActive(true);
    return true;
}

void PreferencesHost::end() {
    cancelRemove();
    dropWindow();
    if (m_model)
        m_model->setActive(false);
    // Deleted later, after the window that binds to them.
    if (m_model)
        m_model.release()->deleteLater();
    if (m_accounts)
        m_accounts.release()->deleteLater();
    if (m_daemon)
        m_daemon.release()->deleteLater();
    // A late answer of the bridge is dropped with it.
    if (m_mcp)
        m_mcp.release()->deleteLater();
    emit prefsChanged();
}

void PreferencesHost::closing() {
    end();
}

void PreferencesHost::removeRow(const QString &rowId) {
    if (!m_model || m_model->indexOf(rowId) < 0)
        return;
    if (rowId.startsWith(QLatin1String(prefrow::SenderPrefix))) {
        m_model->activate(rowId);
        return;
    }
    // An OpenPGP key (Preferences → Security): Remove Key…, which signed
    // mail asks first (preferences_security.go act).
    if (rowId.startsWith(QLatin1String(prefrow::KeyPrefix))) {
        m_model->removeKey(rowId);
        return;
    }
    // A rule (Preferences → Rules): Remove Rule, which the rules bridge
    // asks first (preferences_rules.go).
    if (rowId.startsWith(QLatin1String(prefrow::RulePrefix))) {
        m_model->removeRule(rowId);
        return;
    }
    // A note an assistant proposed (Preferences → AI): Dismiss.
    if (rowId.startsWith(QLatin1String(prefrow::ProposalPrefix))) {
        m_model->dismissProposal(rowId);
        return;
    }
    // ChatGPT's row (Preferences → Integrations): Disconnect, after
    // "Disconnect ChatGPT?" (integrations_page.go removeLocal), in the
    // look of an account's question without its check box.
    if (rowId == QLatin1String(prefrow::ChatGPT)) {
        const QVariantMap q = m_model->chatGPTRemoveQuestion();
        if (q.isEmpty())
            return;
        m_question = accountspage::RemoveQuestion{q.value(QStringLiteral("heading")).toString(),
                                                  q.value(QStringLiteral("body")).toString(),
                                                  q.value(QStringLiteral("confirm")).toString(), QString()};
        m_removeId = rowId;
        m_removeChatGPT = true;
        m_removeData = false;
        emit removeChanged();
        return;
    }
    if (!rowId.startsWith(QLatin1String(prefrow::AccountPrefix)))
        return;
    const QString id = rowId.mid(int(qstrlen(prefrow::AccountPrefix)));
    const QVariantMap q = m_accounts->removeQuestion(id);
    if (q.isEmpty())
        return;
    m_question = accountspage::RemoveQuestion{q.value(QStringLiteral("heading")).toString(), q.value(QStringLiteral("body")).toString(),
                                              q.value(QStringLiteral("confirm")).toString(), q.value(QStringLiteral("check")).toString()};
    m_removeId = id;
    m_removeData = true;
    emit removeChanged();
}

void PreferencesHost::toggleRemoveData() {
    if (m_removeId.isEmpty() || m_removeChatGPT)
        return;
    m_removeData = !m_removeData;
    emit removeChanged();
}

void PreferencesHost::confirmRemove() {
    if (m_removeId.isEmpty())
        return;
    const QString id = m_removeId;
    const bool data = m_removeData;
    const bool chatgpt = m_removeChatGPT;
    cancelRemove();
    if (chatgpt) {
        if (m_model)
            m_model->disconnectChatGPT();
        return;
    }
    m_accounts->remove(id, data);
}

void PreferencesHost::cancelRemove() {
    if (m_removeId.isEmpty())
        return;
    m_removeId.clear();
    m_removeChatGPT = false;
    m_question = {};
    emit removeChanged();
}

void PreferencesHost::toggleEnabled(const QString &rowId) {
    if (!m_model || !rowId.startsWith(QLatin1String(prefrow::AccountPrefix)))
        return;
    const QVariant v = m_model->value(rowId);
    if (v.isValid())
        m_model->setValue(rowId, !v.toBool());
}

void PreferencesHost::moveRow(const QString &rowId, int delta) {
    if (!m_model)
        return;
    // A rule's place in the order the rules run (preferences_rules.go
    // moveBy: Ctrl+Up/Down, Alt+Up/Down).
    if (rowId.startsWith(QLatin1String(prefrow::RulePrefix))) {
        m_model->moveRule(rowId, delta);
        return;
    }
    if (!rowId.startsWith(QLatin1String(prefrow::AccountPrefix)))
        return;
    const QString id = rowId.mid(int(qstrlen(prefrow::AccountPrefix)));
    if (delta < 0)
        m_accounts->moveUp(id);
    else if (delta > 0)
        m_accounts->moveDown(id);
}

QVariantList PreferencesHost::helpSections() const {
    return sheet(keytable::Section::Preferences, Translator::plain(m_catalog->t(QStringLiteral("Preferences"))));
}

// --- JiraWizardHost --------------------------------------------------------------

JiraWizardHost::JiraWizardHost(const Wiring &wiring, QObject *parent)
    : WindowHost(wiring.catalog, parent), m_wiring(wiring) {}

JiraWizardHost::~JiraWizardHost() {
    // The window binds to the flow: it goes first.
    if (m_window)
        delete m_window.data();
    if (m_flow)
        m_flow->close();
    m_flow.reset();
}

bool JiraWizardHost::begin(const std::function<void(JiraWizardFlow *)> &start, const QString &edited) {
    if (m_flow) {
        present();
        return false;
    }
    if (!m_engine || !m_wiring.client)
        return false;
    m_flow = std::make_unique<JiraWizardFlow>(m_wiring.client, m_wiring.catalog);
    m_edited = edited;
    JiraWizardFlow *f = m_flow.get();
    f->setUrlOpener(m_wiring.open);
    if (m_wiring.timeouts)
        f->setTimeouts(*m_wiring.timeouts);
    connect(f, &JiraWizardFlow::toast, this, &WindowHost::showToast);
    // Queued: the flow emits from inside its own reply.
    connect(
        f, &JiraWizardFlow::finished, this,
        [this, f](const QString &accountId) {
            if (m_flow.get() != f)
                return;
            const bool editing = f->editing();
            const QString email = f->saved().email;
            end();
            emit finished(accountId, email, editing);
        },
        Qt::QueuedConnection);
    emit flowChanged();
    if (!makeWindow("JiraWizardWindow.qml", "host")) {
        m_flow.reset();
        m_edited.clear();
        emit flowChanged();
        return false;
    }
    // Started once the window listens: the first page's focus and a
    // token's banner reach it.
    start(f);
    return true;
}

void JiraWizardHost::end() {
    if (m_flow)
        m_flow->close(); // the typed token goes
    dropWindow();
    m_edited.clear();
    if (m_flow) {
        // Deleted after the window, which binds to it.
        m_flow.release()->deleteLater();
    }
}

bool JiraWizardHost::startNew() {
    return begin([](JiraWizardFlow *f) { f->startNew(); }, QString());
}

bool JiraWizardHost::startEdit(const Account &account, ErrorCode reason) {
    return begin([account, reason](JiraWizardFlow *f) { f->startEdit(account, reason); }, account.id);
}

void JiraWizardHost::goOn() {
    if (m_flow)
        m_flow->next();
}

void JiraWizardHost::goBack() {
    if (!m_flow)
        return;
    if (m_flow->canGoBack())
        m_flow->back();
    else
        end();
}

void JiraWizardHost::closing() {
    end();
}

void JiraWizardHost::openTokenHelp() {
    if (m_flow && m_flow->top() == jirawizard::Page::Credentials && !m_flow->helpButton().isEmpty())
        m_flow->openTokenHelp();
}

// --- JiraAccountHost -------------------------------------------------------------

JiraAccountHost::JiraAccountHost(RpcClient *client, const Catalog *catalog, JiraWizardHost *wizard, QObject *parent)
    : WindowHost(catalog, parent), m_client(client), m_wizard(wizard) {
    // The lists by name (JiraAccountController.Senders).
    static const int registered = qmlRegisterUncreatableType<JiraAccountController>(
        "Malachi", 1, 0, "JiraAccountController", QStringLiteral("the settings are the application's"));
    Q_UNUSED(registered);
    // A token the assistant stored for the account on show: the settings
    // ask for the spaces again with it (GTK's OnDone → TokenReplaced).
    connect(m_wizard, &JiraWizardHost::finished, this, [this](const QString &accountId, const QString &, bool editing) {
        if (editing && m_controller && accountId == m_controller->accountId()) {
            m_controller->tokenReplaced();
            present();
        }
    });
}

JiraAccountHost::~JiraAccountHost() {
    if (m_window)
        delete m_window.data();
    m_controller.reset();
}

bool JiraAccountHost::open(const Account &account) {
    if (m_controller) {
        present();
        return false;
    }
    if (!m_engine || !m_client)
        return false;
    m_controller = std::make_unique<JiraAccountController>(m_client, m_catalog, account);
    JiraAccountController *c = m_controller.get();
    connect(
        c, &JiraAccountController::done, this,
        [this, c](const QString &accountId, const QJsonObject &config) {
            if (m_controller.get() != c)
                return;
            end();
            emit saved(accountId, config.value(QStringLiteral("email")).toString());
        },
        Qt::QueuedConnection);
    connect(
        c, &JiraAccountController::closeRequested, this,
        [this, c] {
            if (m_controller.get() == c)
                end();
        },
        Qt::QueuedConnection);
    connect(c, &JiraAccountController::replaceTokenRequested, this, [this, account](const QString &) {
        m_wizard->startEdit(account);
    });
    emit settingsChanged();
    if (!makeWindow("JiraAccountWindow.qml", "host")) {
        m_controller.reset();
        emit settingsChanged();
        return false;
    }
    c->start();
    return true;
}

void JiraAccountHost::save() {
    if (m_controller && m_controller->editable())
        m_controller->submit();
}

void JiraAccountHost::dismiss() {
    end();
}

void JiraAccountHost::end() {
    if (m_controller)
        m_controller->close();
    dropWindow();
    if (m_controller)
        m_controller.release()->deleteLater();
}

// --- ChatGptHost -----------------------------------------------------------------

ChatGptHost::ChatGptHost(const Catalog *catalog, QObject *parent) : WindowHost(catalog, parent) {}

ChatGptHost::~ChatGptHost() {
    if (m_window)
        delete m_window.data();
}

bool ChatGptHost::open() {
    if (m_window) {
        present();
        return false;
    }
    return makeWindow("ChatGptWindow.qml", "host");
}

void ChatGptHost::dismiss() {
    if (!m_window)
        return;
    dropWindow();
    emit closed();
}

// --- SignatureDetailsHost -------------------------------------------------------

SignatureDetailsHost::SignatureDetailsHost(const Catalog *catalog, QObject *parent) : WindowHost(catalog, parent) {}

SignatureDetailsHost::~SignatureDetailsHost() {
    if (m_window)
        delete m_window.data();
}

bool SignatureDetailsHost::open() {
    if (m_window) {
        present();
        return true;
    }
    return makeWindow("SignatureWindow.qml", "host");
}

void SignatureDetailsHost::dismiss() {
    if (!m_window)
        return;
    dropWindow();
    emit closed();
}

// --- RuleEditorHost --------------------------------------------------------------

RuleEditorHost::RuleEditorHost(const Catalog *catalog, QObject *parent) : WindowHost(catalog, parent) {}

RuleEditorHost::~RuleEditorHost() {
    if (m_window)
        delete m_window.data();
}

bool RuleEditorHost::open() {
    if (m_window) {
        present();
        return true;
    }
    return makeWindow("RuleEditorWindow.qml", "host");
}

void RuleEditorHost::dismiss() {
    if (!m_window)
        return;
    dropWindow();
    emit closed();
}

// --- ContactsWindowHost -----------------------------------------------------------

ContactsWindowHost::ContactsWindowHost(const Catalog *catalog, QObject *parent) : WindowHost(catalog, parent) {}

ContactsWindowHost::~ContactsWindowHost() {
    if (m_window)
        delete m_window.data();
}

bool ContactsWindowHost::open() {
    if (m_window) {
        present();
        return true;
    }
    return makeWindow("ContactsWindow.qml", "host");
}

QVariantList ContactsWindowHost::helpSections() const {
    return sheet(keytable::Section::Contacts, Translator::plain(m_catalog->t(QStringLiteral("Contacts"))));
}

// --- AiAccountHost ---------------------------------------------------------------

AiAccountHost::AiAccountHost(RpcClient *client, const Catalog *catalog, QObject *parent)
    : WindowHost(catalog, parent), m_client(client) {}

AiAccountHost::~AiAccountHost() {
    if (m_window)
        delete m_window.data();
    m_controller.reset();
}

bool AiAccountHost::begin(std::unique_ptr<AiAccountController> controller) {
    if (m_controller) {
        present();
        return false;
    }
    if (!m_engine || !m_client)
        return false;
    m_controller = std::move(controller);
    AiAccountController *c = m_controller.get();
    c->setTimeouts(m_timeouts);
    connect(
        c, &AiAccountController::done, this,
        [this, c](const QString &accountId, const QString &name, bool editing) {
            if (m_controller.get() != c)
                return;
            end();
            emit saved(accountId, name, editing);
        },
        Qt::QueuedConnection);
    connect(
        c, &AiAccountController::closeRequested, this,
        [this, c] {
            if (m_controller.get() == c)
                end();
        },
        Qt::QueuedConnection);
    emit accountChanged();
    if (!makeWindow("AiAccountWindow.qml", "host")) {
        m_controller.reset();
        emit accountChanged();
        return false;
    }
    c->start();
    return true;
}

bool AiAccountHost::openNew(const QString &provider) {
    if (m_controller) {
        present();
        return false;
    }
    return begin(std::make_unique<AiAccountController>(m_client, m_catalog, provider));
}

bool AiAccountHost::openEdit(const Account &account, bool replaceKey) {
    if (m_controller) {
        present();
        return false;
    }
    if (!begin(std::make_unique<AiAccountController>(m_client, m_catalog, account)))
        return false;
    if (replaceKey)
        m_controller->replaceKey();
    return true;
}

void AiAccountHost::goOn() {
    if (m_controller)
        m_controller->goOn();
}

void AiAccountHost::dismiss() {
    end();
}

void AiAccountHost::end() {
    if (m_controller)
        m_controller->close();
    dropWindow();
    if (m_controller)
        m_controller.release()->deleteLater();
    emit accountChanged();
}
