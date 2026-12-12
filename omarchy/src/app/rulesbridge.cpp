// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/rulesbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header (written by the build next to the archive):
// omrulesInit, omrulesAction, omrulesOffer, … and, through bridge.h, the
// callbacks.
#include "libomarchygo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>

using namespace malachi;

RulesBridge::RulesBridge(Connection *connection, Translator *translator, Settings *settings, QObject *parent)
    : QObject(parent), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator)
        connect(translator, &Translator::changed, this, &RulesBridge::retranslate);
    if (m_host->rules())
        qWarning("malachi.rules: a second rules bridge takes the mail rules over");
    m_host->setRules(this);
    m_host->updateCatalog();
    omrulesInit();
}

RulesBridge::~RulesBridge() {
    if (!isCurrent())
        return;
    omrulesStop();
    m_host->setRules(nullptr);
}

bool RulesBridge::isCurrent() const { return m_host && m_host->rules() == this; }

bool RulesBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omrulesAction(n.data(), a.data()) != 0;
}

QVariantMap RulesBridge::offer(const QVariantMap &args) const {
    if (!isCurrent())
        return {};
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    char *out = omrulesOffer(a.data());
    if (!out)
        return {};
    const QVariantMap offer = QJsonDocument::fromJson(QByteArray(out)).object().toVariantMap();
    std::free(out);
    return offer;
}

void RulesBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("page")) {
        m_page = o.toVariantMap();
        emit pageChanged();
    } else if (kind == QLatin1String("editor")) {
        m_editor = o.toVariantMap();
        emit editorChanged();
        // The structure after the state: rows built anew read what they
        // show as it is now.
        const QVariantMap shape{{QStringLiteral("open"), o.value("open").toBool()},
                                {QStringLiteral("key"), o.value("key").toString()},
                                {QStringLiteral("conditions"), o.value("conditions").toArray().size()},
                                {QStringLiteral("actions"), o.value("actions").toArray().size()}};
        if (shape != m_shape) {
            m_shape = shape;
            emit shapeChanged();
        }
    } else if (kind == QLatin1String("editorShow")) {
        emit editorRequested();
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("busy")) {
        emit busy(o.value("text").toString());
    } else if (kind == QLatin1String("prefsToast")) {
        emit prefsToast(o.value("text").toString());
    } else if (kind == QLatin1String("question")) {
        emit question(o.toVariantMap());
    } else if (kind == QLatin1String("questionClosed")) {
        emit questionClosed(o.value("id").toInt());
    }
}

void RulesBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("retranslate"));
}
