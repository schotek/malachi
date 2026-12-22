// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/boardbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header (written by the build next to the archive):
// omboardInit, omboardAction, … and, through bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QJsonObject>

using namespace malachi;

BoardBridge::BoardBridge(Connection *connection, Translator *translator, Settings *settings, const Options &options,
                         QObject *parent)
    : QObject(parent), m_translator(translator), m_host(GoHost::acquire(connection, translator, settings)) {
    m_samples = options.samples || !connection || qEnvironmentVariable("MALACHI_BOARD_SAMPLES") == QLatin1String("1");
    if (translator)
        connect(translator, &Translator::changed, this, &BoardBridge::retranslate);
    if (m_host->board())
        qWarning("malachi.board: a second board bridge takes the board over");
    m_host->setBoard(this);
    m_host->updateCatalog();
    omboardInit(m_samples ? 1 : 0);
}

BoardBridge::~BoardBridge() {
    if (!isCurrent())
        return;
    // Before the host may go: the board's calls are answered to nobody and
    // nothing of it runs any more (the Calendar, if any, stays).
    omboardStop();
    m_host->setBoard(nullptr);
    // m_host goes with the members: the last bridge shuts the archive down.
}

bool BoardBridge::isCurrent() const { return m_host && m_host->board() == this; }

bool BoardBridge::attachAssistant(const QString &bridge, const QString &socket) {
    if (!isCurrent() || m_samples)
        return false;
    const QJsonObject config{{"bridge", bridge},
                             {"socket", socket},
                             {"language", m_translator ? m_translator->language() : QString()}};
    QByteArray c = QJsonDocument(config).toJson(QJsonDocument::Compact);
    return omboardAssistant(c.data()) != 0;
}

bool BoardBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omboardAction(n.data(), a.data()) != 0;
}

void BoardBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("state")) {
        m_state = o.toVariantMap();
        emit stateChanged();
    } else if (kind == QLatin1String("detail")) {
        m_detail = o.toVariantMap();
        emit detailChanged();
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("archived")) {
        emit archived(o.toVariantMap());
    } else if (kind == QLatin1String("question")) {
        emit question(o.value("id").toString(), o.value("heading").toString(), o.value("body").toString(),
                      o.value("confirm").toString());
    } else if (kind == QLatin1String("menu")) {
        emit menu(o.toVariantMap());
    } else if (kind == QLatin1String("reply")) {
        emit reply(o.value("account").toString(), o.value("message").toString(), o.value("draft").toString(),
                   o.value("comment").toBool(), o.value("person").toString());
    } else if (kind == QLatin1String("alert")) {
        emit alert(o.value("heading").toString(), o.value("body").toString());
    } else if (kind == QLatin1String("consent")) {
        emit consent(o.value("heading").toString(), o.value("body").toString(), o.value("allow").toString());
    } else if (kind == QLatin1String("openUrl")) {
        emit openUrl(o.value("url").toString());
    } else if (kind == QLatin1String("editAccount")) {
        emit editAccount(o.value("account").toString(), o.value("replaceKey").toBool());
    } else if (kind == QLatin1String("pane")) {
        emit pane(o.toVariantMap());
    } else if (kind == QLatin1String("replyFocus")) {
        emit replyFocus(o.value("pane").toInt());
    } else if (kind == QLatin1String("prefs")) {
        m_prefs = o.toVariantMap();
        emit prefsChanged();
    } else if (kind == QLatin1String("showInMail")) {
        emit showInMail(o.value("accountId").toString(), o.value("messageId").toString(),
                        o.value("folderId").toString(), o.value("threadId").toString());
    }
}

void BoardBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    // Every text of both states again (each once, when it differs); the
    // assistant answers in the new language.
    action(QStringLiteral("tick"), {{QStringLiteral("language"), m_translator ? m_translator->language() : QString()}});
}
