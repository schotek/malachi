// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/syncbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header: omsyncInit, omsyncAction, … and, through
// bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QJsonObject>

using namespace malachi;

SyncBridge::SyncBridge(Connection *connection, Translator *translator, Settings *settings, QObject *parent)
    : QObject(parent), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator)
        connect(translator, &Translator::changed, this, &SyncBridge::retranslate);
    if (m_host->sync())
        qWarning("malachi.sync: a second sync bridge takes the sync group over");
    m_host->setSync(this);
    m_host->updateCatalog();
    omsyncInit();
}

SyncBridge::~SyncBridge() {
    if (!isCurrent())
        return;
    omsyncStop();
    m_host->setSync(nullptr);
}

bool SyncBridge::isCurrent() const { return m_host && m_host->sync() == this; }

bool SyncBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    const bool taken = omsyncAction(n.data(), a.data()) != 0;
    // A typed password leaves no copy here.
    a.fill('\0');
    return taken;
}

void SyncBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    if (kind == QLatin1String("state")) {
        m_state = QJsonDocument::fromJson(json).object().toVariantMap();
        emit stateChanged();
    }
}

void SyncBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("retranslate"));
}
