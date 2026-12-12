// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/accountwizard/jira_flow.go and the page tags of
// ui/internal/accountwizard/jira.go.

#include "core/jirawizardflow.h"

#include "core/apimethods.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"
#include "core/signin.h"

#include <QVariantMap>

namespace malachi {

using namespace jirawizard;

namespace {

// The navigation tags of the pages, by page.
const char *const PageTags[] = {"site", "credentials", "spaces"};

// The result of a call read into T; a result that does not read is the
// daemon's fault, like an answer that is not one of the protocol.
template <typename T>
bool readResult(const CallResult &r, T *out, CallError *error) {
    if (!r.ok) {
        *error = r.error;
        return false;
    }
    QString problem;
    if (!T::fromJson(r.result, out, &problem)) {
        error->kind = CallError::Kind::Protocol;
        error->error.message = problem;
        return false;
    }
    return true;
}

} // namespace

JiraWizardFlow::JiraWizardFlow(RpcClient *client, const Catalog *catalog, QObject *parent)
    : QObject(parent), m_client(client), m_tr(catalog), m_texts(wizardTexts(*catalog)) {}

JiraWizardFlow::~JiraWizardFlow() = default;

QString JiraWizardFlow::tagOf(Page page) {
    return QString::fromLatin1(PageTags[int(page)]);
}

bool JiraWizardFlow::pageOfTag(const QString &tag, Page *out) {
    for (int i = 0; i < 3; ++i) {
        if (tag == QLatin1String(PageTags[i])) {
            if (out)
                *out = Page(i);
            return true;
        }
    }
    return false;
}

// --- presentation ----------------------------------------------------------------

QVariantList JiraWizardFlow::pagesVariant() const {
    QVariantList out;
    for (const Page p : m_pages)
        out.append(int(p));
    return out;
}

QString JiraWizardFlow::title() const {
    if (editing())
        return m_tr->t(QStringLiteral("Edit Account"));
    return m_texts.title;
}

QString JiraWizardFlow::deployment() const {
    if (!m_site)
        return QString::fromLatin1(jiradeployment::Cloud);
    return m_site->deployment;
}

CredentialPage JiraWizardFlow::credentialPage() const {
    return credentialFields(deployment(), *m_tr);
}

QString JiraWizardFlow::pageTitle(int page) const {
    switch (Page(page)) {
    case Page::Credentials:
        return m_tr->t(QStringLiteral("Sign In"));
    case Page::Spaces:
        return m_texts.spacesTitle;
    case Page::Site:
        break;
    }
    return m_texts.siteTitle;
}

QString JiraWizardFlow::nextLabel(int page) const {
    if (Page(page) == Page::Spaces)
        return m_tr->t(QStringLiteral("_Add Account"));
    if (Page(page) == Page::Credentials && editing())
        return m_tr->t(QStringLiteral("_Save"));
    return m_tr->t(QStringLiteral("_Next"));
}

QString JiraWizardFlow::emailLabel() const {
    return m_tr->t(QStringLiteral("E-mail Address"));
}

QVariantList JiraWizardFlow::spacesVariant() const {
    QVariantList out;
    for (const SpaceRow &r : m_rows) {
        out.append(QVariantMap{{QStringLiteral("id"), r.id},
                               {QStringLiteral("title"), r.title},
                               {QStringLiteral("count"), r.count},
                               {QStringLiteral("serviceDesk"), r.serviceDesk},
                               {QStringLiteral("selected"), m_selected.contains(r.id)}});
    }
    return out;
}

// --- lifecycle -------------------------------------------------------------------

void JiraWizardFlow::startNew() {
    start();
}

void JiraWizardFlow::startEdit(const Account &account, ErrorCode reason) {
    m_editing = account;
    m_editingConfig = AccountInput::fromConfig(account.config);
    m_pages = {Page::Credentials};
    m_email = account.config.email;
    JiraConfig jc;
    if (jiraConfigOf(account.config, &jc)) {
        m_siteInput = jc.siteUrl;
        AccountDetectSiteResult site;
        site.kind = AccountKind::Jira;
        site.kindName = QStringLiteral("jira");
        site.siteUrl = jc.siteUrl;
        site.deployment = jc.deployment;
        site.cloudId = jc.cloudId;
        m_site = site;
        m_login = jc.login;
        m_offlineDays = offlineChoices().at(indexOfOfflineDays(jc.offlineDays));
        m_onlyMine = jc.onlyMine;
    }
    m_tokenRequest = reason;
    start();
}

void JiraWizardFlow::start() {
    if (m_started)
        return;
    setSiteCheck(checkSiteInput(m_siteInput, *m_tr));
    // What startEdit filled in reaches a window that already binds to the
    // flow (Go fills the entries of the dialog it builds then).
    emit siteChanged();
    emit credentialsChanged();
    emit emailFieldChanged();
    emit optionsChanged();
    emit credentialPageChanged();
    emitPages();
    m_started = true;
    showTokenRequest();
}

void JiraWizardFlow::requestToken(ErrorCode reason) {
    if (!editing())
        return;
    m_tokenRequest = reason;
    if (m_started)
        showTokenRequest();
}

void JiraWizardFlow::showTokenRequest() {
    const ErrorCode reason = m_tokenRequest;
    if (!editing() || reason == ErrorCode(0))
        return;
    m_tokenRequest = ErrorCode(0);
    const Failure f = failureOf(Step::Save, classOf(reason), deployment(), true, *m_tr);
    if (!f.banner.isEmpty())
        setBanner(Page::Credentials, f.banner);
    flag(TokenField);
    focus(TokenField);
}

void JiraWizardFlow::close() {
    if (m_closed)
        return;
    m_closed = true;
    ++m_op;
    const bool wasBusy = busy();
    m_progress.clear();
    if (wasBusy)
        emit busyChanged();
    // The typed token goes with the assistant (and with its property).
    if (!m_token.isEmpty()) {
        m_token.clear();
        emit credentialsChanged();
    }
}

// --- inputs from the view --------------------------------------------------------

void JiraWizardFlow::setSite(const QString &raw) {
    if (raw == m_siteInput)
        return;
    m_siteInput = raw;
    emit siteChanged();
    setSiteCheck(checkSiteInput(raw, *m_tr));
    clear(SiteField);
    setBanner(Page::Site, QString());
    if (!editing() && m_site) {
        m_site.reset();
        setDetected(QString());
    }
}

void JiraWizardFlow::setCredentials(const QString &login, const QString &token) {
    const QString l = editing() ? m_login : login;
    if (l == m_login && token == m_token)
        return;
    if (l != m_login)
        clear(LoginField);
    if (token != m_token)
        clear(TokenField);
    m_login = l;
    m_token = token;
    emit credentialsChanged();
    setBanner(Page::Credentials, QString());
}

void JiraWizardFlow::setEmail(const QString &v) {
    if (v == m_email)
        return;
    m_email = v;
    clear(EmailField);
}

void JiraWizardFlow::setSpace(const QString &id, bool on) {
    bool known = false;
    for (const Space &s : std::as_const(m_spaces))
        known = known || s.id == id;
    if (!known || on == m_selected.contains(id))
        return;
    if (on)
        m_selected.insert(id);
    else
        m_selected.remove(id);
    // The rows' check boxes and the count follow (Go leaves them to the
    // view).
    emit spacesChanged();
    m_spacesProblem = jirawizard::spacesProblem(int(m_selected.size()), *m_tr);
    emit spacesProblemChanged();
    setBanner(Page::Spaces, QString());
}

void JiraWizardFlow::setOnlyMine(bool on) {
    if (on == m_onlyMine)
        return;
    m_onlyMine = on;
    emit optionsChanged();
}

void JiraWizardFlow::setOfflineIndex(int index) {
    const QList<int> &choices = offlineChoices();
    if (index < 0 || index >= choices.size())
        return;
    const int days = choices.at(index);
    if (days == m_offlineDays)
        return;
    m_offlineDays = days;
    emit optionsChanged();
    if (!editing() && top() == Page::Spaces && !m_spaces.isEmpty())
        refreshCounts();
}

void JiraWizardFlow::next() {
    if (m_closed || busy())
        return;
    switch (top()) {
    case Page::Site:
        detect();
        return;
    case Page::Credentials:
        if (editing())
            save();
        else
            loadSpaces();
        return;
    case Page::Spaces:
        add();
        return;
    }
}

void JiraWizardFlow::back() {
    if (!canGoBack())
        return;
    ++m_op;
    setBusy(QString());
    m_pages.removeLast();
    emitPages();
}

void JiraWizardFlow::openTokenHelp() {
    const QString url = credentialPage().helpUrl;
    if (url.isEmpty())
        return;
    if (!signin::browserUrl(url)) {
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"), {QStringLiteral("not an https address")}));
        return;
    }
    if (!m_opener) {
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"), {QStringLiteral("no browser")}));
        return;
    }
    if (!m_opener(QUrl(url, QUrl::StrictMode)))
        emit toast(m_tr->t(QStringLiteral("The link could not be opened: %s"),
                           {QStringLiteral("the desktop did not open it")}));
}

// --- navigation and fields -------------------------------------------------------

void JiraWizardFlow::emitPages() {
    emit pagesChanged();
}

void JiraWizardFlow::push(Page page) {
    const qsizetype i = m_pages.indexOf(page);
    if (i >= 0)
        m_pages = m_pages.mid(0, i + 1);
    else
        m_pages.append(page);
    emitPages();
}

void JiraWizardFlow::popTo(Page page) {
    const qsizetype i = m_pages.indexOf(page);
    if (i < 0 || i + 1 >= m_pages.size())
        return;
    m_pages = m_pages.mid(0, i + 1);
    emitPages();
}

void JiraWizardFlow::setBusy(const QString &text) {
    if (m_progress == text)
        return;
    m_progress = text;
    emit busyChanged();
}

void JiraWizardFlow::setBanner(Page page, const QString &text) {
    m_banners[int(page)] = text;
    emit bannerChanged(int(page), text);
}

void JiraWizardFlow::setSiteCheck(const SiteCheck &check) {
    m_siteCheck = check;
    emit siteCheckChanged();
}

void JiraWizardFlow::setDetected(const QString &text) {
    m_detected = text;
    emit detectedChanged();
}

void JiraWizardFlow::flag(int fields) {
    m_problems = fields;
    emit problemsChanged();
}

void JiraWizardFlow::clear(Field field) {
    if (!(m_problems & field))
        return;
    m_problems &= ~int(field);
    emit problemsChanged();
}

Credentials JiraWizardFlow::credentials() const {
    Credentials c;
    c.password = trimmedToken();
    return c;
}

Setup JiraWizardFlow::setup(const AccountDetectSiteResult &site) const {
    Setup s;
    s.site = site;
    s.login = m_login;
    s.email = m_email;
    s.onlyMine = m_onlyMine;
    s.offlineDays = m_offlineDays;
    for (const Space &sp : m_spaces) {
        if (m_selected.contains(sp.id))
            s.spaces.append(sp);
    }
    return s;
}

void JiraWizardFlow::fail(Step step, const CallError &error) {
    failClass(step, classify(error), &error);
}

void JiraWizardFlow::failClass(Step step, ErrorClass cls, const CallError *error) {
    const Failure f = failureOf(step, cls, deployment(), editing(), *m_tr);
    popTo(f.page);
    setBanner(f.page, bannerOf(f, error));
    if (f.page == Page::Site && (cls == ErrorClass::Invalid || cls == ErrorClass::Server)) {
        flag(SiteField);
        focus(SiteField);
    } else if (f.page == Page::Credentials && (cls == ErrorClass::AuthFailed || cls == ErrorClass::AuthRequired)) {
        flag(TokenField);
        focus(TokenField);
    }
}

QString JiraWizardFlow::bannerOf(const Failure &failure, const CallError *error) const {
    if (!failure.banner.isEmpty() || !error)
        return failure.banner;
    return reading::rpcErrorText(failure.what, *error, *m_tr);
}

// --- the site ------------------------------------------------------------------

void JiraWizardFlow::detect() {
    const SiteCheck check = checkSiteInput(m_siteInput, *m_tr);
    if (!check.ok) {
        setSiteCheck(check);
        flag(SiteField);
        focus(SiteField);
        return;
    }
    setBanner(Page::Site, QString());
    if (!m_client)
        return;
    setBusy(m_texts.lookingUp);
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountDetectSite), accountDetectSiteParams(m_siteInput.trimmed()),
        [this, op](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            setBusy(QString());
            detectedSite(r);
        },
        m_timeouts.detectSite);
}

void JiraWizardFlow::detectedSite(const CallResult &r) {
    AccountDetectSiteResult res;
    CallError error;
    if (!readResult(r, &res, &error)) {
        fail(Step::Detect, error);
        return;
    }
    if (res.kind != AccountKind::Jira || res.siteUrl.isEmpty()) {
        // Not a site this client can add: as the daemon's serverError
        // says, it is not Jira.
        failClass(Step::Detect, ErrorClass::Server, nullptr);
        return;
    }
    m_site = res;
    setDetected(jirawizard::detected(res, *m_tr));
    emit credentialPageChanged();
    push(Page::Credentials);
    if (res.deployment == QLatin1String(jiradeployment::Cloud) && m_login.isEmpty())
        focus(LoginField);
    else
        focus(TokenField);
}

// --- the credentials -------------------------------------------------------------

int JiraWizardFlow::credentialsProblems() const {
    int p = 0;
    if (deployment() == QLatin1String(jiradeployment::Cloud) && !accountwizard::validateEmail(m_login))
        p |= LoginField;
    if (trimmedToken().isEmpty())
        p |= TokenField;
    return p;
}

void JiraWizardFlow::showCredentialsProblems(int fields) {
    flag(fields);
    if (fields == TokenField)
        setBanner(Page::Credentials, credentialPage().tokenPrompt);
    if (fields & LoginField)
        focus(LoginField);
    else
        focus(TokenField);
}

void JiraWizardFlow::loadSpaces() {
    if (!m_site) {
        popTo(Page::Site);
        return;
    }
    if (const int p = credentialsProblems()) {
        showCredentialsProblems(p);
        return;
    }
    setBanner(Page::Credentials, QString());
    listSpaces(*m_site, false);
}

void JiraWizardFlow::refreshCounts() {
    if (!m_site)
        return;
    for (Space &s : m_spaces)
        s.issues = -1;
    showSpaces();
    listSpaces(*m_site, true);
}

void JiraWizardFlow::showSpaces() {
    m_rows = jirawizard::spaceRows(m_spaces, *m_tr);
    emit spacesListed();
    emit spacesChanged();
}

void JiraWizardFlow::listSpaces(const AccountDetectSiteResult &site, bool refresh) {
    if (!m_client)
        return;
    Setup s = setup(site);
    s.spaces.clear();
    const QJsonObject params = accountListSpacesParams(QString(), s.config(), credentials(), true);
    setBusy(m_texts.loadingSpaces);
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountListSpaces), params,
        [this, op, site, refresh](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            setBusy(QString());
            AccountListSpacesResult res;
            CallError error;
            if (readResult(r, &res, &error)) {
                spacesLoaded(res, site, refresh);
            } else if (refresh) {
                // The page stays; only the estimates are missing.
                const Failure f = failureOf(Step::Spaces, classify(error), site.deployment, false, *m_tr);
                setBanner(Page::Spaces, bannerOf(f, &error));
            } else {
                fail(Step::Spaces, error);
            }
        },
        m_timeouts.listSpaces);
}

void JiraWizardFlow::spacesLoaded(const AccountListSpacesResult &res, const AccountDetectSiteResult &site,
                                  bool refresh) {
    if (m_spacesSite != site.siteUrl)
        m_selected.clear();
    m_spacesSite = site.siteUrl;
    m_user = res.user;
    m_spaces = res.spaces;
    QSet<QString> listed;
    for (const Space &s : std::as_const(m_spaces))
        listed.insert(s.id);
    m_selected.intersect(listed);
    if (!refresh && m_selected.isEmpty() && m_spaces.size() == 1) {
        // A single space is what the user means.
        m_selected.insert(m_spaces.first().id);
    }
    m_needsEmail = needsEmail(site.deployment, res.user);
    if (site.deployment != QLatin1String(jiradeployment::Cloud) && !m_needsEmail)
        m_email = res.user.email.trimmed();
    showSpaces();
    m_spacesProblem = jirawizard::spacesProblem(int(m_selected.size()), *m_tr);
    emit spacesProblemChanged();
    emit emailFieldChanged();
    if (!refresh) {
        setBanner(Page::Spaces, QString());
        push(Page::Spaces);
    }
}

// --- saving ----------------------------------------------------------------------

void JiraWizardFlow::add() {
    if (!m_site) {
        popTo(Page::Site);
        return;
    }
    const QString problem = jirawizard::spacesProblem(int(m_selected.size()), *m_tr);
    if (!problem.isEmpty()) {
        setBanner(Page::Spaces, problem);
        return;
    }
    Setup s = setup(*m_site);
    if (m_needsEmail) {
        QString address;
        if (!accountwizard::validateEmail(m_email, &address)) {
            flag(EmailField);
            focus(EmailField);
            return;
        }
        s.email = address;
    }
    setBanner(Page::Spaces, QString());
    store(s.config(), m_texts.adding);
}

void JiraWizardFlow::save() {
    if (!m_editing)
        return;
    if (trimmedToken().isEmpty()) {
        showCredentialsProblems(TokenField);
        return;
    }
    setBanner(Page::Credentials, QString());
    if (!m_client)
        return;
    const QJsonObject params = accountListSpacesParams(m_editing->id, m_editingConfig, credentials(), false);
    setBusy(m_texts.saving);
    const int op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountListSpaces), params,
        [this, op](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            AccountListSpacesResult res;
            CallError error;
            if (!readResult(r, &res, &error)) {
                setBusy(QString());
                fail(Step::Save, error);
                return;
            }
            store(m_editingConfig, m_texts.saving);
        },
        m_timeouts.listSpaces);
}

void JiraWizardFlow::store(const AccountInput &config, const QString &progress) {
    if (!m_client)
        return;
    const Credentials creds = credentials();
    setBusy(progress);
    const int op = ++m_op;
    const bool edit = editing();
    const QString editId = edit ? m_editing->id : QString();
    const QJsonObject params =
        edit ? accountUpdateParams(editId, config, creds) : accountAddParams(config, creds);
    const QLatin1String method(edit ? method::AccountUpdate : method::AccountAdd);
    m_client->call(
        this, method, params,
        [this, op, config, edit, editId](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            setBusy(QString());
            QString id = editId;
            if (!r.ok) {
                fail(Step::Save, r.error);
                return;
            }
            if (!edit) {
                AccountAddResult res;
                CallError error;
                if (!readResult(r, &res, &error)) {
                    fail(Step::Save, error);
                    return;
                }
                id = res.accountId;
            }
            m_saved = config;
            emit finished(id);
        },
        m_timeouts.add);
}

} // namespace malachi
