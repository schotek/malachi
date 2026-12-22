// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/waitingdrafts.h"

#include "core/apimethods.h"
#include "core/connection.h"
#include "core/rpcclient.h"

#include <QJsonObject>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcWaiting, "malachi.waitingdrafts")

namespace malachi {
namespace pendingdraft {

QString waitingText(const QList<Draft> &drafts, const Catalog &tr) {
    const qsizetype n = drafts.size();
    if (n == 0)
        return QString();
    if (n == 1) {
        const QString subject = waitingSubject(drafts.first().subject);
        if (!subject.isEmpty())
            return tr.t(QStringLiteral("A draft from the assistant is waiting: %s"), {subject});
        return tr.t(QStringLiteral("A draft from the assistant is waiting"));
    }
    return tr.n(QStringLiteral("%d draft from the assistant is waiting"),
                QStringLiteral("%d drafts from the assistant are waiting"), n);
}

QString waitingTooltip(const QList<Draft> &drafts, const Catalog &tr) {
    if (drafts.size() == 1)
        return tr.t(QStringLiteral("Open Draft"));
    return tr.t(QStringLiteral("Show the Drafts Folder"));
}

WaitingOpen waitingOpens(const QList<Draft> &drafts) {
    WaitingOpen out;
    if (drafts.isEmpty())
        return out;
    out.ok = true;
    out.accountId = drafts.first().accountId;
    if (drafts.size() == 1) {
        out.single = true;
        out.draft = drafts.first();
    }
    return out;
}

QString waitingSubject(const QString &subject) {
    QString out;
    int n = 0;
    bool space = false;
    for (const char32_t r : subject.toUcs4()) {
        if (QChar::isSpace(r)) {
            space = !out.isEmpty();
            continue;
        }
        // Control, format (zero-width, direction) characters: dropped.
        const QChar::Category cat = QChar::category(r);
        if (cat == QChar::Other_Control || cat == QChar::Other_Format)
            continue;
        if (n >= WaitingSubjectRunes) {
            while (out.endsWith(QLatin1Char(' ')))
                out.chop(1);
            return out + QChar(0x2026);
        }
        if (space) {
            out += QLatin1Char(' ');
            ++n;
            space = false;
        }
        out += QString::fromUcs4(&r, 1);
        ++n;
    }
    return out;
}

} // namespace pendingdraft

WaitingDrafts::WaitingDrafts(QObject *parent) : QObject(parent) {}

void WaitingDrafts::attach(Connection *connection) {
    m_client = connection->client();
    connect(connection, &Connection::notification, this, &WaitingDrafts::handleNotification);
    // A lost daemon: nothing is known until the accounts are listed again.
    connect(connection, &Connection::lost, this, [this] {
        ++m_generation;
        m_accountsKnown = false;
        m_accounts.clear();
        show({});
    });
}

void WaitingDrafts::setCatalog(const Catalog *catalog) {
    m_catalog = catalog;
    emit changed();
}

void WaitingDrafts::setAccounts(const QStringList &accountIds) {
    const QSet<QString> set(accountIds.cbegin(), accountIds.cend());
    if (m_accountsKnown && set == m_accounts)
        return;
    m_accountsKnown = true;
    m_accounts = set;
    refresh();
}

void WaitingDrafts::refresh() {
    const quint64 generation = ++m_generation;
    if (!m_client) {
        show({});
        return;
    }
    m_client->call(this, QString::fromLatin1(method::DraftList), QJsonObject{{QStringLiteral("assistant"), true}},
                   [this, generation](const CallResult &r) { answered(r, generation); });
}

void WaitingDrafts::answered(const CallResult &result, quint64 generation) {
    if (generation != m_generation)
        return; // an older question's answer
    DraftListResult res;
    QString problem;
    if (!result.ok) {
        // A daemon from before the list refuses it: no hint.
        qCDebug(lcWaiting) << "draft.list assistant failed:" << result.error.method;
        show({});
        return;
    }
    if (!DraftListResult::fromJson(result.result, &res, &problem)) {
        qCDebug(lcWaiting) << "draft.list assistant:" << problem;
        show({});
        return;
    }
    show(res.drafts);
}

void WaitingDrafts::show(const QList<Draft> &drafts) {
    m_drafts = drafts;
    emit changed();
}

void WaitingDrafts::handleNotification(const QString &method, const QJsonObject &) {
    if (method != QLatin1String(notify::DraftsChanged) || !m_accountsKnown)
        return;
    refresh();
}

QString WaitingDrafts::text() const {
    return pendingdraft::waitingText(m_drafts, m_catalog ? *m_catalog : m_english);
}

QString WaitingDrafts::tooltip() const {
    if (m_drafts.isEmpty())
        return QString();
    return pendingdraft::waitingTooltip(m_drafts, m_catalog ? *m_catalog : m_english);
}

void WaitingDrafts::activate() {
    const pendingdraft::WaitingOpen o = pendingdraft::waitingOpens(m_drafts);
    if (!o.ok)
        return;
    if (o.single) {
        ComposeParams p;
        p.kind = ComposeKind::Edit;
        p.accountId = o.draft.accountId;
        p.draftId = o.draft.id;
        emit composeRequested(p);
        return;
    }
    emit draftsFolderRequested(o.accountId);
}

} // namespace malachi
