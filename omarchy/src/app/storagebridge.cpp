// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/storagebridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header: omstorageInit, omstorageAction, … and,
// through bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QJsonObject>

using namespace malachi;

StorageBridge::StorageBridge(Connection *connection, Translator *translator, Settings *settings, QObject *parent)
    : QObject(parent), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator)
        connect(translator, &Translator::changed, this, &StorageBridge::retranslate);
    if (m_host->storage())
        qWarning("malachi.storage: a second web storage bridge takes the assistant over");
    m_host->setStorage(this);
    m_host->updateCatalog();
    omstorageInit();
}

StorageBridge::~StorageBridge() {
    if (!isCurrent())
        return;
    omstorageStop();
    m_host->setStorage(nullptr);
}

bool StorageBridge::isCurrent() const { return m_host && m_host->storage() == this; }

bool StorageBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omstorageAction(n.data(), a.data()) != 0;
}

void StorageBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("state")) {
        m_state = o.toVariantMap();
        emit stateChanged();
    } else if (kind == QLatin1String("raise")) {
        emit raised();
    } else if (kind == QLatin1String("openUrl")) {
        emit openUrl(o.value("url").toString());
    }
}

void StorageBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("retranslate"));
}
