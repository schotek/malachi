// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/aiaccount.h"

#include "core/apimethods.h"
#include "core/integrations.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QUrl>

namespace malachi {

namespace aiaccount {

namespace {

constexpr int MaxBaseUrlBytes = 2048;
constexpr int MaxModelBytes = 256;
// api.AssistantConsentVersion.
constexpr int ConsentVersion = 1;

} // namespace

bool normalizeBaseUrl(const QString &raw, QString *out) {
    const QString s = raw.trimmed();
    if (s.isEmpty() || s.toUtf8().size() > MaxBaseUrlBytes)
        return false;
    for (const QChar c : s) {
        if (c.isSpace() || c.category() == QChar::Other_Control || c.category() == QChar::Other_Format
            || c == QLatin1Char('\\'))
            return false;
    }
    const QUrl u(s, QUrl::StrictMode);
    if (!u.isValid())
        return false;
    const QString scheme = u.scheme().toLower();
    if ((scheme != QLatin1String("http") && scheme != QLatin1String("https")) || u.host().isEmpty())
        return false;
    QString host = u.host().toLower();
    if (host.contains(QLatin1Char(':')))
        host = QLatin1Char('[') + host + QLatin1Char(']');
    if (u.port() >= 0)
        host += QLatin1Char(':') + QString::number(u.port());
    QString path = u.path(QUrl::FullyEncoded);
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    const QString result = scheme + QStringLiteral("://") + host + path;
    if (result.toUtf8().size() > MaxBaseUrlBytes)
        return false;
    if (out)
        *out = result;
    return true;
}

bool isLoopback(const QString &host) {
    QString h = host.toLower();
    if (h.endsWith(QLatin1Char('.')))
        h.chop(1);
    if (h == QLatin1String("localhost") || h.endsWith(QLatin1String(".localhost")))
        return true;
    if (h.startsWith(QLatin1Char('[')) && h.endsWith(QLatin1Char(']')))
        h = h.mid(1, h.size() - 2);
    const QHostAddress ip(h);
    return !ip.isNull() && ip.isLoopback();
}

int checkModel(const QString &raw) {
    const QString s = raw.trimmed();
    if (s.isEmpty())
        return 1;
    if (s.toUtf8().size() > MaxModelBytes)
        return 2;
    for (const QChar c : s) {
        if (c.category() == QChar::Other_Control)
            return 2;
    }
    return 0;
}

Consent consentTexts(const QString &provider, const Catalog &tr) {
    Consent c;
    c.common = tr.t(QStringLiteral(
        "The assistant sends the prompt, the text you write, the mail it reads for you and that mail's attachments "
        "to the provider. It can read mail and prepare drafts; it cannot send, delete or move messages."));
    // TRANSLATORS: check box of the AI provider dialog; Save needs it on.
    c.checkbox = tr.t(QStringLiteral("Allow Malachi Mail to send mail to this provider"));
    if (provider == QLatin1String(integrations::ProviderAnthropic)) {
        c.heading = tr.t(QStringLiteral("Send Mail to Anthropic?"));
        c.specific = tr.t(QStringLiteral("They go to Anthropic under its API terms, which do not use data sent "
                                         "through the API for training by default."));
    } else if (provider == QLatin1String(integrations::ProviderOpenAI)) {
        c.heading = tr.t(QStringLiteral("Send Mail to OpenAI?"));
        c.specific = tr.t(QStringLiteral("They go to OpenAI under its API terms, which do not use data sent "
                                         "through the API for training by default."));
    } else {
        // TRANSLATORS: consent heading of an OpenAI-compatible server the user set the address of.
        c.heading = tr.t(QStringLiteral("Send Mail to Your Server?"));
        c.specific = tr.t(
            QStringLiteral("They go to the server at the address you set. Over http they travel unencrypted."));
    }
    return c;
}

Failure failureOf(ErrorCode code, const Catalog &tr) {
    switch (code) {
    case ErrorCode::AuthFailed:
        return {tr.t(QStringLiteral("The provider refused the API key")), FieldKey};
    case ErrorCode::AuthRequired:
        return {tr.t(QStringLiteral("Enter the API key")), FieldKey};
    case ErrorCode::NetworkError:
    case ErrorCode::Offline:
        return {tr.t(QStringLiteral("The provider could not be reached")), FieldServer};
    case ErrorCode::ServerTimeout:
        return {tr.t(QStringLiteral("The provider did not answer in time")), FieldServer};
    case ErrorCode::TLSError:
        return {tr.t(QStringLiteral("The connection to the provider is not secure")), FieldServer};
    case ErrorCode::ServerError:
        return {tr.t(QStringLiteral("The provider answered with an error")), FieldNone};
    case ErrorCode::AssistantConsentRequired:
        return {tr.t(QStringLiteral("Allow sending mail to the provider first")), FieldConsent};
    default:
        return {};
    }
}

} // namespace aiaccount

using namespace aiaccount;

AiAccountController::AiAccountController(RpcClient *client, const Catalog *catalog, const QString &provider,
                                         QObject *parent)
    : QObject(parent), m_client(client), m_tr(catalog), m_provider(provider) {
    init();
}

AiAccountController::AiAccountController(RpcClient *client, const Catalog *catalog, const Account &account,
                                         QObject *parent)
    : QObject(parent), m_client(client), m_tr(catalog), m_accountId(account.id), m_stored(account.config.raw) {
    m_name = account.config.name;
    const QJsonObject ai = m_stored.value(QLatin1String("ai")).toObject();
    m_provider = ai.value(QLatin1String("provider")).toString();
    m_baseUrl = ai.value(QLatin1String("baseUrl")).toString();
    m_model = ai.value(QLatin1String("model")).toString();
    m_boardModel = ai.value(QLatin1String("boardModel")).toString();
    init();
}

void AiAccountController::init() {
    if (m_provider != QLatin1String(integrations::ProviderAnthropic)
        && m_provider != QLatin1String(integrations::ProviderOpenAI))
        m_provider = QLatin1String(integrations::ProviderOpenAICompatible);
}

QString AiAccountController::title() const {
    return editing() ? m_tr->t(QStringLiteral("Edit Account")) : m_tr->t(QStringLiteral("Add AI Provider"));
}

QString AiAccountController::providerName() const {
    return integrations::providerName(m_provider, *m_tr);
}

bool AiAccountController::usesServer() const {
    return m_provider == QLatin1String(integrations::ProviderOpenAICompatible);
}

// The fixed texts of the window, by name.
QVariantMap AiAccountController::texts() const {
    const Catalog &tr = *m_tr;
    const Consent c = consentTexts(m_provider, tr);
    QString hint = tr.t(QStringLiteral("The server's base URL, usually ending in /v1. For example:"));
    // AddressExamples: product names and their usual addresses.
    static const char *const examples[][2] = {
        {"Ollama", "http://localhost:11434/v1"},          {"llama.cpp", "http://127.0.0.1:9931/v1"},
        {"LM Studio", "http://localhost:1234/v1"},        {"vLLM", "http://localhost:8000/v1"},
        {"OpenRouter", "https://openrouter.ai/api/v1"},   {"Groq", "https://api.groq.com/openai/v1"},
        {"Mistral", "https://api.mistral.ai/v1"},         {"Together", "https://api.together.ai/v1"},
    };
    for (const auto &e : examples)
        hint += QLatin1Char('\n') + QLatin1String(e[0]) + QStringLiteral("  ") + QLatin1String(e[1]);
    return {{QStringLiteral("provider"), tr.t(QStringLiteral("Provider"))},
            {QStringLiteral("name"), tr.t(QStringLiteral("Account Name"))},
            {QStringLiteral("server"), tr.t(QStringLiteral("Server Address"))},
            {QStringLiteral("serverHint"), hint},
            {QStringLiteral("keyStored"), tr.t(QStringLiteral("Key stored"))},
            {QStringLiteral("replaceKey"), tr.t(QStringLiteral("Replace Key…"))},
            {QStringLiteral("keepKey"), tr.t(QStringLiteral("Keep the Stored Key"))},
            {QStringLiteral("model"), tr.t(QStringLiteral("Model"))},
            {QStringLiteral("modelHint"), tr.t(QStringLiteral("Choose one of the provider's models or type its id"))},
            {QStringLiteral("boardModel"), tr.t(QStringLiteral("Board Model"))},
            {QStringLiteral("boardModelHint"),
             tr.t(QStringLiteral("The model of the board's triage; empty uses the account's model"))},
            {QStringLiteral("consentHeading"), c.heading},
            {QStringLiteral("consentCheckbox"), c.checkbox}};
}

QString AiAccountController::keyLabel() const {
    if (m_replacing)
        return m_tr->t(QStringLiteral("New API Key"));
    if (keyOptional())
        return m_tr->t(QStringLiteral("API Key (optional)"));
    return m_tr->t(QStringLiteral("API Key"));
}

bool AiAccountController::needsConsent() const {
    if (!editing())
        return true;
    const QJsonValue c = m_stored.value(QLatin1String("ai")).toObject().value(QLatin1String("consent"));
    return !c.isObject() || c.toObject().value(QLatin1String("version")).toInt() < ConsentVersion;
}

QString AiAccountController::httpWarning() const {
    if (!usesServer())
        return QString();
    QString u;
    if (!normalizeBaseUrl(m_baseUrl, &u))
        return QString();
    const QUrl url(u);
    if (url.scheme() != QLatin1String("http") || isLoopback(url.host()))
        return QString();
    // TRANSLATORS: %s is the host of an OpenAI-compatible server reached over plain http.
    return m_tr->t(QStringLiteral("The API key and your mail travel unencrypted over http to %s."), {url.host()});
}

QString AiAccountController::consentBody() const {
    const Consent c = consentTexts(m_provider, *m_tr);
    QString body = c.common + QStringLiteral("\n\n") + c.specific;
    const QString w = httpWarning();
    if (!w.isEmpty())
        body += QLatin1Char(' ') + w;
    return body;
}

bool AiAccountController::sameHost(const QString &a, const QString &b) const {
    QString ua, ub;
    const bool oka = normalizeBaseUrl(a, &ua), okb = normalizeBaseUrl(b, &ub);
    if (!oka || !okb)
        return oka == okb;
    return QUrl(ua).host() == QUrl(ub).host();
}

bool AiAccountController::connected() const {
    if (m_tested && m_testOk)
        return true;
    if (!keyStored())
        return false;
    const QString stored = m_stored.value(QLatin1String("ai")).toObject().value(QLatin1String("baseUrl")).toString();
    return sameHost(m_baseUrl, stored);
}

QString AiAccountController::nextLabel() const {
    if (!connected())
        return m_tr->t(QStringLiteral("_Test"));
    return editing() ? m_tr->t(QStringLiteral("_Save")) : m_tr->t(QStringLiteral("_Add Account"));
}

QJsonObject AiAccountController::config() const {
    QJsonObject cfg = m_stored;
    cfg.insert(QStringLiteral("kind"), QStringLiteral("ai"));
    cfg.insert(QStringLiteral("name"), m_name.trimmed());
    QJsonObject ai{{QStringLiteral("provider"), m_provider}, {QStringLiteral("model"), m_model.trimmed()}};
    if (!m_boardModel.trimmed().isEmpty())
        ai.insert(QStringLiteral("boardModel"), m_boardModel.trimmed());
    const QJsonObject old = m_stored.value(QLatin1String("ai")).toObject();
    if (usesServer()) {
        QString u;
        if (normalizeBaseUrl(m_baseUrl, &u))
            ai.insert(QStringLiteral("baseUrl"), u);
        // The pin of an edited account stays while its host does.
        const QString pin = old.value(QLatin1String("certificateSha256")).toString();
        if (!pin.isEmpty() && sameHost(m_baseUrl, old.value(QLatin1String("baseUrl")).toString()))
            ai.insert(QStringLiteral("certificateSha256"), pin);
    }
    if (old.value(QLatin1String("consent")).isObject())
        ai.insert(QStringLiteral("consent"), old.value(QLatin1String("consent")));
    cfg.insert(QStringLiteral("ai"), ai);
    return cfg;
}

// The key as typed when it goes with the call: always when adding, when
// editing only as a replacement.
QJsonObject AiAccountController::credentials() const {
    if (editing() && !m_replacing)
        return {};
    const QString key = m_key.trimmed();
    if (key.isEmpty())
        return {};
    return {{QStringLiteral("password"), key}};
}

bool AiAccountController::isChanged() const {
    if (!editing())
        return true;
    if (m_replacing && !m_key.isEmpty())
        return true;
    if (needsConsent() && m_consent)
        return true;
    return config() != m_stored;
}

Field AiAccountController::check(bool forSave, bool forTest, QString *problem) const {
    const Catalog &tr = *m_tr;
    const auto say = [problem](Field f, const QString &text) {
        if (problem)
            *problem = text;
        return f;
    };
    if (m_name.trimmed().isEmpty())
        return say(FieldName, tr.t(QStringLiteral("Enter a name for the account")));
    if (usesServer()) {
        if (m_baseUrl.trimmed().isEmpty())
            // TRANSLATORS: the address example stays as it is.
            return say(FieldServer, tr.t(QStringLiteral("Enter the server's address, such as http://localhost:11434/v1")));
        if (!normalizeBaseUrl(m_baseUrl, nullptr))
            return say(FieldServer, tr.t(QStringLiteral("This is not a web address")));
    }
    if (!keyOptional() && (!editing() || m_replacing) && m_key.trimmed().isEmpty())
        return say(FieldKey, tr.t(QStringLiteral("Enter the API key")));
    switch (checkModel(m_model)) {
    case 1:
        if (!forTest)
            return say(FieldModel, tr.t(QStringLiteral("Enter or choose a model")));
        break;
    case 2:
        return say(FieldModel, tr.t(QStringLiteral("This is not a model id")));
    default:
        break;
    }
    if (!m_boardModel.trimmed().isEmpty() && checkModel(m_boardModel) == 2)
        return say(FieldBoardModel, tr.t(QStringLiteral("This is not a model id")));
    if (forSave && needsConsent() && !m_consent)
        return say(FieldConsent, tr.t(QStringLiteral("Allow sending mail to the provider first")));
    if (problem)
        problem->clear();
    return FieldNone;
}

void AiAccountController::start() {
    if (!editing() || !m_client)
        return;
    // assistant.providerModels: the model row has the provider's models
    // without a test; a failure leaves it to the typed id.
    const quint64 op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AssistantProviderModels), QJsonObject{{QStringLiteral("accountId"), m_accountId}},
        [this, op](const CallResult &r) {
            if (m_closed || op != m_op || !r.ok || m_tested)
                return;
            QStringList ids;
            for (const QJsonValue &v : r.object().value(QLatin1String("models")).toArray()) {
                const QString id = v.toObject().value(QLatin1String("id")).toString();
                if (!id.isEmpty())
                    ids << id;
            }
            m_models = ids;
            emit changed();
        },
        m_timeouts.modelsMs);
}

void AiAccountController::close() {
    m_closed = true;
    m_progress.clear();
    m_saving = false;
    m_key.clear();
}

void AiAccountController::edited(Field field) {
    if (m_problem == field || !m_banner.isEmpty()) {
        m_banner.clear();
        m_problem = FieldNone;
    }
    emit changed();
}

void AiAccountController::setName(const QString &v) {
    if (m_saving || v == m_name)
        return;
    m_name = v;
    edited(FieldName);
}

void AiAccountController::setBaseUrl(const QString &v) {
    if (m_saving || v == m_baseUrl)
        return;
    m_baseUrl = v;
    // The last test was about another server.
    m_tested = false;
    m_testOk = false;
    m_testText.clear();
    edited(FieldServer);
}

void AiAccountController::setKey(const QString &v) {
    if (m_saving || v == m_key)
        return;
    m_key = v;
    m_tested = false;
    m_testOk = false;
    m_testText.clear();
    edited(FieldKey);
}

void AiAccountController::setModel(const QString &v) {
    if (m_saving || v == m_model)
        return;
    m_model = v;
    edited(FieldModel);
}

void AiAccountController::setBoardModel(const QString &v) {
    if (m_saving || v == m_boardModel)
        return;
    m_boardModel = v;
    edited(FieldBoardModel);
}

void AiAccountController::setConsent(bool on) {
    if (m_saving || on == m_consent)
        return;
    m_consent = on;
    edited(FieldConsent);
}

void AiAccountController::pickModel(int index) {
    if (index >= 0 && index < m_models.size())
        setModel(m_models.at(index));
}

void AiAccountController::replaceKey() {
    if (m_saving || !editing() || m_replacing)
        return;
    m_replacing = true;
    m_key.clear();
    m_tested = false;
    m_testOk = false;
    m_testText.clear();
    edited(FieldKey);
    emit focusWanted(FieldKey);
}

void AiAccountController::keepKey() {
    if (m_saving || !m_replacing)
        return;
    m_replacing = false;
    m_key.clear();
    m_tested = false;
    m_testOk = false;
    m_testText.clear();
    edited(FieldKey);
}

void AiAccountController::fail(Field field, const QString &banner) {
    m_banner = banner;
    m_problem = field;
    emit changed();
    if (field != FieldNone)
        emit focusWanted(field);
}

void AiAccountController::setProgress(const QString &text) {
    m_progress = text;
    emit changed();
}

Failure AiAccountController::failure(const QString &what, const CallError &error) const {
    Failure f;
    if (error.kind == CallError::Kind::Daemon)
        f = failureOf(error.error.code, *m_tr);
    if (f.banner.isEmpty())
        f.banner = reading::rpcErrorText(what, error, *m_tr);
    if (f.field == FieldServer && !usesServer())
        f.field = FieldNone;
    return f;
}

void AiAccountController::runTest() {
    if (m_closed || busy() || !m_client)
        return;
    QString problem;
    const Field field = check(false, true, &problem);
    if (field != FieldNone) {
        fail(field, problem);
        return;
    }
    m_tested = false;
    m_testOk = false;
    m_testText.clear();
    m_banner.clear();
    m_problem = FieldNone;
    QJsonObject params{{QStringLiteral("config"), config()}, {QStringLiteral("credentials"), credentials()}};
    if (editing())
        params.insert(QStringLiteral("accountId"), m_accountId);
    // TRANSLATORS: progressive form for the RPC error text
    const QString what = m_tr->t(QStringLiteral("Testing the connection"));
    setProgress(what);
    const quint64 op = ++m_op;
    m_client->call(
        this, QLatin1String(method::AccountTest), params,
        [this, op, what](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            m_progress.clear();
            m_tested = true;
            if (!r.ok) {
                const Failure f = failure(what, r.error);
                m_testText = f.banner;
                m_problem = f.field;
                emit changed();
                return;
            }
            const QJsonObject ai = r.object().value(QLatin1String("ai")).toObject();
            if (ai.value(QLatin1String("ok")).toBool()) {
                QStringList ids;
                for (const QJsonValue &v : ai.value(QLatin1String("models")).toArray()) {
                    const QString id = v.toObject().value(QLatin1String("id")).toString();
                    if (!id.isEmpty())
                        ids << id;
                }
                m_models = ids;
                m_testOk = true;
                m_testText = ids.isEmpty() ? m_tr->t(QStringLiteral("Connected"))
                                           // TRANSLATORS: status of the AI provider dialog after a test; %d is the number of models the provider listed.
                                           : m_tr->n(QStringLiteral("Connected · %d model"),
                                                     QStringLiteral("Connected · %d models"), ids.size(),
                                                     {int(ids.size())});
                emit changed();
                return;
            }
            const QJsonObject e = ai.value(QLatin1String("error")).toObject();
            Failure f;
            if (!e.isEmpty())
                f = failureOf(ErrorCode(e.value(QLatin1String("code")).toInt()), *m_tr);
            if (f.banner.isEmpty())
                f.banner = m_tr->t(QStringLiteral("The provider could not be reached"));
            if (f.field == FieldServer && !usesServer())
                f.field = FieldNone;
            m_testText = f.banner;
            m_problem = f.field;
            emit changed();
        },
        m_timeouts.testMs);
}

void AiAccountController::save() {
    if (m_closed || busy() || !connected() || !m_client)
        return;
    QString problem;
    const Field field = check(true, false, &problem);
    if (field != FieldNone) {
        fail(field, problem);
        return;
    }
    if (editing() && !isChanged()) {
        emit closeRequested();
        return;
    }
    QJsonObject cfg = config();
    if (needsConsent() && m_consent) {
        QJsonObject ai = cfg.value(QLatin1String("ai")).toObject();
        ai.insert(QStringLiteral("consent"), QJsonObject{{QStringLiteral("version"), ConsentVersion}});
        cfg.insert(QStringLiteral("ai"), ai);
    }
    m_banner.clear();
    m_problem = FieldNone;
    m_saving = true;
    const bool adding = !editing();
    const QString what = adding ? m_tr->t(QStringLiteral("Adding the account"))
                                : m_tr->t(QStringLiteral("Saving the account"));
    setProgress(what);
    QJsonObject params{{QStringLiteral("config"), cfg}, {QStringLiteral("credentials"), credentials()}};
    if (!adding)
        params.insert(QStringLiteral("accountId"), m_accountId);
    const quint64 op = ++m_op;
    const QString name = cfg.value(QLatin1String("name")).toString();
    m_client->call(
        this, QLatin1String(adding ? method::AccountAdd : method::AccountUpdate), params,
        [this, op, what, adding, name](const CallResult &r) {
            if (m_closed || op != m_op)
                return;
            m_saving = false;
            m_progress.clear();
            if (!r.ok) {
                const Failure f = failure(what, r.error);
                fail(f.field, f.banner);
                return;
            }
            // The key is write-only: it leaves the form once stored.
            m_key.clear();
            m_replacing = false;
            const QString id = adding ? r.object().value(QLatin1String("accountId")).toString() : m_accountId;
            emit changed();
            emit done(id, name, !adding);
        },
        m_timeouts.saveMs);
}

void AiAccountController::goOn() {
    if (connected())
        save();
    else
        runTest();
}

} // namespace malachi
