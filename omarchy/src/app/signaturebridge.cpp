// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/signaturebridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header (written by the build next to the archive):
// omsigInit, omsigAction, omsigBadge, … and, through bridge.h, the
// callbacks.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>

using namespace malachi;

SignatureBridge::SignatureBridge(Connection *connection, Translator *translator, Settings *settings, QObject *parent)
    : QObject(parent), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator)
        connect(translator, &Translator::changed, this, &SignatureBridge::retranslate);
    if (m_host->signatures())
        qWarning("malachi.signatures: a second signature bridge takes signed mail over");
    m_host->setSignatures(this);
    m_host->updateCatalog();
    omsigInit();
}

SignatureBridge::~SignatureBridge() {
    if (!isCurrent())
        return;
    omsigStop();
    m_host->setSignatures(nullptr);
}

bool SignatureBridge::isCurrent() const { return m_host && m_host->signatures() == this; }

bool SignatureBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omsigAction(n.data(), a.data()) != 0;
}

QVariantMap SignatureBridge::badge(const QVariantMap &summary) const {
    if (summary.isEmpty() || !isCurrent())
        return QVariantMap{{QStringLiteral("shown"), false}};
    QByteArray s = QJsonDocument(QJsonObject::fromVariantMap(summary)).toJson(QJsonDocument::Compact);
    char *out = omsigBadge(s.data());
    if (!out)
        return QVariantMap{{QStringLiteral("shown"), false}};
    const QVariantMap badge = QJsonDocument::fromJson(QByteArray(out)).object().toVariantMap();
    std::free(out);
    return badge;
}

bool SignatureBridge::open(const QVariantMap &verdict) {
    const QVariantMap summary = verdict.value(QStringLiteral("summary")).toMap();
    if (summary.isEmpty())
        return false;
    return action(QStringLiteral("open"), {{QStringLiteral("messageId"), verdict.value(QStringLiteral("messageId"))},
                                           {QStringLiteral("from"), verdict.value(QStringLiteral("from"))},
                                           {QStringLiteral("summary"), summary}});
}

bool SignatureBridge::canImport(const QString &text) const {
    QByteArray t = text.toUtf8();
    return omsigPasted(t.data()) != 0;
}

void SignatureBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("details")) {
        m_details = o.toVariantMap();
        emit detailsChanged();
    } else if (kind == QLatin1String("detailsShow")) {
        emit detailsRequested();
    } else if (kind == QLatin1String("keys")) {
        m_keys = o.toVariantMap();
        emit keysChanged();
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("prefsToast")) {
        emit prefsToast(o.value("text").toString());
    } else if (kind == QLatin1String("question")) {
        emit question(o.toVariantMap());
    } else if (kind == QLatin1String("questionClosed")) {
        emit questionClosed(o.value("id").toInt());
    }
}

void SignatureBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("retranslate"));
    ++m_revision;
    emit revisionChanged();
}
