// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/assistantbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

// The Go archive's own header (written by the build next to the archive):
// omassistantInit, omassistantAction, … and, through bridge.h, the
// callbacks.
#include "libomarchygo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>

using namespace malachi;

AssistantBridge::AssistantBridge(Connection *connection, Translator *translator, Settings *settings,
                                 const Options &options, QObject *parent)
    : QObject(parent),
      m_transcript(QVariantMap{{QStringLiteral("kind"), QString()},
                               {QStringLiteral("id"), 0},
                               {QStringLiteral("label"), QString()},
                               {QStringLiteral("text"), QString()},
                               {QStringLiteral("streaming"), false},
                               {QStringLiteral("done"), false},
                               {QStringLiteral("retry"), false},
                               {QStringLiteral("retryLabel"), QString()},
                               {QStringLiteral("offer"), QString()},
                               {QStringLiteral("offerLabel"), QString()},
                               {QStringLiteral("action"), QString()},
                               {QStringLiteral("blocks"), QVariantList()},
                               {QStringLiteral("proposal"), QVariantMap()},
                               {QStringLiteral("event"), QVariantMap()},
                               {QStringLiteral("task"), QVariantMap()}}),
      m_host(GoHost::acquire(connection, translator, settings)) {
    // The Assistant needs no daemon: its links carry the API's ids, which
    // Claude reads through the bridge.
    m_samples = options.samples;
    m_sampleAssistant = options.samples && options.sampleAssistant;
    m_translator = translator;
    if (translator)
        connect(translator, &Translator::changed, this, &AssistantBridge::retranslate);
    if (m_host->assistant())
        qWarning("malachi.assistant: a second assistant bridge takes the menu over");
    m_host->setAssistant(this);
    m_host->updateCatalog();
    omassistantInit(m_samples ? 1 : 0);
}

AssistantBridge::~AssistantBridge() {
    if (!isCurrent())
        return;
    omassistantStop();
    m_host->setAssistant(nullptr);
}

bool AssistantBridge::isCurrent() const { return m_host && m_host->assistant() == this; }

bool AssistantBridge::attach(const QString &bridge, const QString &socket, bool withChatGPT) {
    if (!isCurrent() || m_samples)
        return false;
    const QJsonObject config{{"bridge", bridge},
                             {"socket", socket},
                             {"language", m_translator ? m_translator->language() : QString()},
                             {"chatgpt", withChatGPT}};
    QByteArray c = QJsonDocument(config).toJson(QJsonDocument::Compact);
    return omassistantAttach(c.data()) != 0;
}

bool AssistantBridge::attachSamples() {
    if (!isCurrent() || !m_sampleAssistant)
        return false;
    const QJsonObject config{{"language", m_translator ? m_translator->language() : QString()}};
    QByteArray c = QJsonDocument(config).toJson(QJsonDocument::Compact);
    return omassistantAttachSamples(c.data()) != 0;
}

bool AssistantBridge::quit() {
    if (!isCurrent())
        return true;
    return action(QStringLiteral("quit"));
}

bool AssistantBridge::action(const QString &name, const QVariantMap &args) {
    if (!isCurrent())
        return false;
    // A window that goes takes its row along.
    if (name == QLatin1String("composeClose"))
        m_compose.remove(args.value(QStringLiteral("window")).toString());
    QByteArray n = name.toUtf8();
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    return omassistantAction(n.data(), a.data()) != 0;
}

bool AssistantBridge::canAskFile(const QString &contentType) {
    return action(QStringLiteral("canAskFile"), {{QStringLiteral("contentType"), contentType}});
}

QVariantMap AssistantBridge::menu(const QVariantMap &args) const {
    if (!isCurrent())
        return {};
    QByteArray a = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
    char *out = omassistantMenu(a.data());
    if (!out)
        return {};
    const QVariantMap menu = QJsonDocument::fromJson(QByteArray(out)).object().toVariantMap();
    std::free(out);
    return menu;
}

void AssistantBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (kind == QLatin1String("state")) {
        m_state = o.toVariantMap();
        emit stateChanged();
    } else if (kind == QLatin1String("prefs")) {
        m_prefs = o.toVariantMap();
        emit prefsChanged();
    } else if (kind == QLatin1String("openLink")) {
        emit openLink(o.value("url").toString());
    } else if (kind == QLatin1String("toast")) {
        emit toast(o.value("text").toString());
    } else if (kind == QLatin1String("setUp")) {
        emit setUpRequested();
    } else if (kind == QLatin1String("chatgpt")) {
        m_chatgpt = o.toVariantMap();
        emit chatgptChanged();
    } else if (kind == QLatin1String("chatgptShow")) {
        emit chatgptRequested();
    } else if (kind == QLatin1String("chatgptToast")) {
        emit chatgptToast(o.value("text").toString());
    } else if (kind == QLatin1String("prefsToast")) {
        emit prefsToast(o.value("text").toString());
    } else if (kind == QLatin1String("quitReady")) {
        emit quitReady();
    } else if (kind == QLatin1String("panel")) {
        // The transcript by its items' keys (a row that stays keeps its
        // delegate), the rest as the panel's map.
        QList<QVariantMap> rows;
        for (const QJsonValue &v : o.value("items").toArray())
            rows.append(v.toObject().toVariantMap());
        QVariantMap panel = o.toVariantMap();
        panel.remove(QStringLiteral("items"));
        m_transcript.setRows(rows);
        m_panel = panel;
        emit panelChanged();
    } else if (kind == QLatin1String("consent")) {
        emit consent(o.value("heading").toString(), o.value("body").toString(), o.value("allow").toString());
    } else if (kind == QLatin1String("answerLink")) {
        emit answerLink(o.value("url").toString());
    } else if (kind == QLatin1String("openDraft")) {
        emit openDraft(o.value("account").toString(), o.value("draft").toString());
    } else if (kind == QLatin1String("panelReveal")) {
        emit panelRevealRequested();
    } else if (kind == QLatin1String("panelFocus")) {
        emit panelFocusRequested();
    } else if (kind == QLatin1String("panelRestore")) {
        emit panelRestoreRequested(o.value("text").toString());
    } else if (kind == QLatin1String("panelAsk")) {
        emit panelAskRequested(o.value("text").toString());
    } else if (kind == QLatin1String("calendarFollow")) {
        emit calendarFollowRequested();
    } else if (kind == QLatin1String("panelResolve")) {
        QStringList ids;
        for (const QJsonValue &v : o.value("ids").toArray())
            ids.append(v.toString());
        emit panelResolveRequested(o.value("token").toInt(), o.value("account").toString(), ids);
    } else if (kind == QLatin1String("compose")) {
        const QString window = o.value("window").toString();
        if (window.isEmpty())
            return;
        m_compose.insert(window, o.toVariantMap());
        emit composeChanged(window);
    } else if (kind == QLatin1String("composeInstruction")) {
        emit composeInstruction(o.value("window").toString(), o.value("text").toString());
    } else if (kind == QLatin1String("composeFocus")) {
        emit composeFocus(o.value("window").toString(), o.value("field").toString());
    } else if (kind == QLatin1String("composeTarget")) {
        emit composeTargetRequested(o.value("window").toString());
    } else if (kind == QLatin1String("composeApply")) {
        emit composeApply(o.value("window").toString(), o.value("text").toString(), o.value("below").toBool(),
                          o.value("own").toBool());
    } else if (kind == QLatin1String("oneShotConsent")) {
        emit oneShotConsent(o.value("token").toInt(), o.value("window").toString(), o.value("heading").toString(),
                            o.value("body").toString(), o.value("allow").toString());
    } else if (kind == QLatin1String("search")) {
        emit searchResult(o.value("text").toString(), o.value("search").toBool());
    }
}

void AssistantBridge::retranslate() {
    if (!isCurrent())
        return;
    m_host->updateCatalog();
    action(QStringLiteral("tick"), {{QStringLiteral("language"), m_translator ? m_translator->language() : QString()}});
}
