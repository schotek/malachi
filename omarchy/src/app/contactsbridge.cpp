// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/contactsbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header (written by the build next to the archive):
// omcontactsInit, omcontactsAction, … and, through bridge.h, the
// callbacks.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QJsonObject>

using namespace malachi;

ContactsBridge::ContactsBridge(Connection *connection, Translator *translator, Settings *settings, const Options &options,
                               QObject *parent)
    : QObject(parent), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator)
        connect(translator, &Translator::changed, this, &ContactsBridge::retranslate);
    if (m_host->contacts())
        qWarning("malachi.contacts: a second contacts bridge takes the Contacts window over");
    m_host->setContacts(this);
    m_host->updateCatalog();
    omcontactsInit(options.samples ? 1 : 0);
}

ContactsBridge::~ContactsBridge() {
    if (!isCurrent())
        return;
    omcontactsStop();
    m_host->setContacts(nullptr);
}

bool ContactsBridge::isCurrent() const { return m_host && m_host->contacts() == this; }

bool ContactsBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omcontactsAction(n.data(), a.data()) != 0;
}

bool ContactsBridge::confirmQuit() {
    if (!isCurrent())
        return true;
    return action(QStringLiteral("confirmQuit"));
}

bool ContactsBridge::showContact(const QString &contactId) {
    return action(QStringLiteral("showContact"), {{QStringLiteral("id"), contactId}});
}

bool ContactsBridge::newContactFrom(const QString &name, const QString &address, const QString &bookId) {
    return action(QStringLiteral("newContactFrom"), {{QStringLiteral("name"), name},
                                                     {QStringLiteral("address"), address},
                                                     {QStringLiteral("bookId"), bookId}});
}

bool ContactsBridge::watchAddresses(const QString &key, const QString &accountId, const QStringList &addresses) {
    if (key.isEmpty())
        return false;
    return action(QStringLiteral("chipsWatch"), {{QStringLiteral("id"), key},
                                                 {QStringLiteral("accountId"), accountId},
                                                 {QStringLiteral("addresses"), addresses}});
}

QVariantMap ContactsBridge::chipItem(const QString &key, const QString &address) const {
    // contact.lookup's keys (contactsctl.NormalAddress): trimmed, lower case.
    const QVariantMap header = m_chips.value(QStringLiteral("headers")).toMap().value(key).toMap();
    return header.value(address.trimmed().toLower()).toMap();
}

void ContactsBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("state")) {
        m_state = o.toVariantMap();
        emit stateChanged();
        // The structure after the state: fields built anew read what they
        // show as it is now.
        const QJsonObject form = o.value("form").toObject();
        const QString key = form.isEmpty() ? QString() : form.value("key").toString();
        if (key != m_formKey) {
            m_formKey = key;
            m_formShape = form.toVariantMap();
            emit formKeyChanged();
        }
    } else if (kind == QLatin1String("photos")) {
        m_photos = o.value("photos").toObject().toVariantMap();
        emit photosChanged();
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("question")) {
        emit question(o.toVariantMap());
    } else if (kind == QLatin1String("questionClosed")) {
        emit questionClosed(o.value("id").toInt());
    } else if (kind == QLatin1String("show")) {
        emit windowRequested();
    } else if (kind == QLatin1String("closed")) {
        emit windowClosed();
    } else if (kind == QLatin1String("compose")) {
        emit composeRequested(o.value("name").toString(), o.value("address").toString(), o.value("accountId").toString());
    } else if (kind == QLatin1String("showMail")) {
        emit showMailRequested(o.value("text").toString());
    } else if (kind == QLatin1String("copy")) {
        emit copyRequested(o.value("text").toString());
    } else if (kind == QLatin1String("openLink")) {
        emit openLinkRequested(o.value("url").toString());
    } else if (kind == QLatin1String("signIn")) {
        emit signInRequested(o.value("account").toString());
    } else if (kind == QLatin1String("openPreferences")) {
        emit preferencesRequested();
    } else if (kind == QLatin1String("quit")) {
        emit quitAnswered(o.value("ok").toBool());
    } else if (kind == QLatin1String("chips")) {
        m_chips = o.toVariantMap();
        emit chipsChanged();
    } else if (kind == QLatin1String("adder")) {
        m_adder = o.toVariantMap();
        emit adderChanged();
    } else if (kind == QLatin1String("chipToast")) {
        emit chipToast(o.value("owner").toString(), o.value("text").toString());
    } else if (kind == QLatin1String("prefs")) {
        m_prefsPage = o.toVariantMap();
        emit prefsPageChanged();
    } else if (kind == QLatin1String("prefsToast")) {
        emit prefsToast(o.value("text").toString());
    }
}

void ContactsBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("retranslate"));
}
