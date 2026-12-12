// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/aiaccount (controller.go, text.go, failure.go) with
// its tests: the dialog that adds an AI provider account (kind ai,
// docs/plans/ai-api.md §6.1, docs/api.md §4.1) or edits one. The provider
// is fixed (the catalogue entry of Preferences → Integrations chose it, an
// existing account keeps its own); the form is the account's name, the
// server address of an OpenAI-compatible server, the API key (write-only:
// "Key stored" and Replace Key… once the account exists), the model and
// the board's model, and the consent to send mail to the provider. Test is
// account.test, which lists the provider's models; Save is account.add or
// account.update, and waits for a test that reached the provider. The key
// goes only to the daemon, which keeps it in the keyring; this object
// forgets it once it is stored and never writes it anywhere.
//
// Not ported: the certificate pin of an https server (Trust, Forget). An
// edited account keeps the pin it has; a refused certificate is said as
// "not secure" and the pin is left to another client for now.
//
// Every text a provider sends (its model ids, its refusals) is plain text.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace malachi {

class RpcClient;
struct CallError;

namespace aiaccount {

// A field that can be flagged and take the keyboard (aiaccount.Field).
enum Field { FieldNone = 0, FieldName, FieldServer, FieldKey, FieldModel, FieldBoardModel, FieldConsent };

// NormalizeBaseURL: the address as the daemon stores it (http or https, a
// host, no user info, query or fragment, the host lower case, no trailing
// slash, at most 2048 bytes); false for anything else.
bool normalizeBaseUrl(const QString &raw, QString *out);
// IsLoopback: localhost, a name under .localhost, a loopback address.
bool isLoopback(const QString &host);
// checkModel: 0 fine, 1 missing, 2 not a model id.
int checkModel(const QString &raw);

// The consent of a provider kind (ConsentTexts).
struct Consent {
    QString heading;
    QString common;
    QString specific;
    QString checkbox;
};
Consent consentTexts(const QString &provider, const Catalog &tr);

// FailureOf: the banner and field of a failed call by its code; an empty
// banner leaves the client's general sentence.
struct Failure {
    QString banner;
    Field field = FieldNone;
};
Failure failureOf(ErrorCode code, const Catalog &tr);

} // namespace aiaccount

class AiAccountController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString providerName READ providerName CONSTANT)
    Q_PROPERTY(bool editing READ editing CONSTANT)
    Q_PROPERTY(bool usesServer READ usesServer CONSTANT)
    Q_PROPERTY(QVariantMap texts READ texts CONSTANT)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString baseUrl READ baseUrl NOTIFY changed)
    Q_PROPERTY(QString key READ key NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString boardModel READ boardModel NOTIFY changed)
    Q_PROPERTY(bool consent READ consent NOTIFY changed)
    Q_PROPERTY(bool keyStored READ keyStored NOTIFY changed)
    Q_PROPERTY(bool replacing READ replacing NOTIFY changed)
    Q_PROPERTY(QString keyLabel READ keyLabel NOTIFY changed)
    Q_PROPERTY(QStringList models READ models NOTIFY changed)
    Q_PROPERTY(int modelIndex READ modelIndex NOTIFY changed)
    Q_PROPERTY(bool needsConsent READ needsConsent NOTIFY changed)
    Q_PROPERTY(QString consentBody READ consentBody NOTIFY changed)
    Q_PROPERTY(QString httpWarning READ httpWarning NOTIFY changed)
    Q_PROPERTY(QString banner READ banner NOTIFY changed)
    Q_PROPERTY(int problem READ problem NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool unlocked READ unlocked NOTIFY changed)
    Q_PROPERTY(QString testText READ testText NOTIFY changed)
    Q_PROPERTY(bool testOk READ testOk NOTIFY changed)
    // Enter: Test until the provider was reached, then Add Account or Save.
    Q_PROPERTY(QString nextLabel READ nextLabel NOTIFY changed)

public:
    struct Timeouts {
        int testMs = 60000;
        int saveMs = 90000;
        int modelsMs = 30000;
    };

    // Adding an account of `provider` ("anthropic", "openai",
    // "openaiCompatible"; anything else is the last).
    AiAccountController(RpcClient *client, const Catalog *catalog, const QString &provider, QObject *parent = nullptr);
    // Editing `account` (its provider wins).
    AiAccountController(RpcClient *client, const Catalog *catalog, const Account &account, QObject *parent = nullptr);

    void setTimeouts(const Timeouts &t) { m_timeouts = t; }

    QString title() const;
    QString providerName() const;
    QString provider() const { return m_provider; }
    bool editing() const { return !m_accountId.isEmpty(); }
    QString accountId() const { return m_accountId; }
    bool usesServer() const;
    bool keyOptional() const { return usesServer(); }
    QVariantMap texts() const;

    QString name() const { return m_name; }
    QString baseUrl() const { return m_baseUrl; }
    QString key() const { return m_key; }
    QString model() const { return m_model; }
    QString boardModel() const { return m_boardModel; }
    bool consent() const { return m_consent; }
    bool keyStored() const { return editing() && !m_replacing; }
    bool replacing() const { return m_replacing; }
    QString keyLabel() const;
    QStringList models() const { return m_models; }
    int modelIndex() const { return int(m_models.indexOf(m_model.trimmed())); }
    bool needsConsent() const;
    QString consentBody() const;
    QString httpWarning() const;
    QString banner() const { return m_banner; }
    int problem() const { return m_problem; }
    QString progress() const { return m_progress; }
    bool busy() const { return !m_progress.isEmpty(); }
    bool connected() const;
    bool unlocked() const { return connected() && !m_saving; }
    QString testText() const { return m_testText; }
    bool testOk() const { return m_testOk; }
    QString nextLabel() const;
    // A form that differs from the stored account; always true when adding.
    bool isChanged() const;
    // The first problem of the form, FieldNone when none (Check).
    aiaccount::Field check(bool forSave, bool forTest, QString *problem = nullptr) const;

    // Asks the daemon for the provider's models of an edited account.
    void start();
    // The window went: every late answer is dropped.
    void close();

    Q_INVOKABLE void setName(const QString &v);
    Q_INVOKABLE void setBaseUrl(const QString &v);
    Q_INVOKABLE void setKey(const QString &v);
    Q_INVOKABLE void setModel(const QString &v);
    Q_INVOKABLE void setBoardModel(const QString &v);
    Q_INVOKABLE void setConsent(bool on);
    Q_INVOKABLE void pickModel(int index);
    // Replace Key…, and taking it back.
    Q_INVOKABLE void replaceKey();
    Q_INVOKABLE void keepKey();
    // account.test with the form.
    Q_INVOKABLE void runTest();
    // account.add or account.update.
    Q_INVOKABLE void save();
    // Enter: Test until connected, else Save.
    Q_INVOKABLE void goOn();

    // The configuration the form would store (config()).
    QJsonObject config() const;

signals:
    void changed();
    // Saved: the account and its name; editing when it existed.
    void done(const QString &accountId, const QString &name, bool editing);
    // Nothing to save in an edited form: the window just closes.
    void closeRequested();
    // A field to give the keyboard to (a flagged one).
    void focusWanted(int field);

private:
    void init();
    QJsonObject credentials() const;
    void edited(aiaccount::Field field);
    void fail(aiaccount::Field field, const QString &banner);
    void setProgress(const QString &text);
    void tested(const QJsonObject &ai, bool ok, const CallError *error);
    aiaccount::Failure failure(const QString &what, const CallError &error) const;
    bool sameHost(const QString &a, const QString &b) const;

    RpcClient *m_client;
    const Catalog *m_tr;
    QString m_provider;
    QString m_accountId;
    QJsonObject m_stored; // the edited account's config as sent
    QString m_name, m_baseUrl, m_key, m_model, m_boardModel;
    bool m_consent = false;
    bool m_replacing = false;
    QStringList m_models;
    bool m_tested = false;
    bool m_testOk = false;
    QString m_testText;
    QString m_banner;
    int m_problem = aiaccount::FieldNone;
    QString m_progress;
    bool m_saving = false;
    bool m_closed = false;
    quint64 m_op = 0;
    Timeouts m_timeouts;
};

} // namespace malachi
