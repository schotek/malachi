// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/accountservices.h"

namespace malachi::accountservices {

namespace {

bool parseService(const QString &name, Service *out) {
    for (Service s : services()) {
        if (serviceName(s) == name) {
            *out = s;
            return true;
        }
    }
    return false;
}

} // namespace

QList<Service> services() {
    return {Service::Calendar, Service::Contacts};
}

QString serviceName(Service s) {
    return s == Service::Contacts ? QStringLiteral("contacts") : QStringLiteral("calendar");
}

QString capabilityOf(Service s) {
    return s == Service::Contacts ? QString::fromLatin1(ContactsCapability) : QString::fromLatin1(capability::Calendar);
}

QList<Service> offered(const AccountInput &config, const std::optional<QStringList> &capabilities) {
    if (config.protocol() != AccountKind::Graph)
        return {};
    const QStringList caps = capabilities ? *capabilities : capability::mail();
    QList<Service> out;
    for (Service s : services()) {
        if (caps.contains(capabilityOf(s)))
            out.append(s);
    }
    return out;
}

QList<Service> offeredForNew(const AccountInput &config) {
    return offered(config, QStringList{QString::fromLatin1(capability::Calendar), QString::fromLatin1(ContactsCapability)});
}

bool isOn(const AccountInput &config, Service s) {
    if (s == Service::Calendar)
        return config.rest.value(QLatin1String("calendar")).toObject().value(QLatin1String("sync")).toBool();
    switch (config.protocol()) {
    case AccountKind::Graph:
        return config.graph &&
               config.graph->rest.value(QLatin1String("contacts")).toObject().value(QLatin1String("sync")).toBool();
    case AccountKind::CalDav:
        return config.rest.value(QLatin1String("caldav")).toObject().value(QLatin1String("contacts")).toBool();
    default:
        return false;
    }
}

AccountInput apply(AccountInput config, const QMap<Service, bool> &on) {
    if (config.protocol() != AccountKind::Graph)
        return config;
    for (Service s : services()) {
        if (!on.contains(s))
            continue;
        const bool want = on.value(s);
        if (s == Service::Calendar) {
            const QJsonValue present = config.rest.value(QLatin1String("calendar"));
            if (want || present.isObject()) {
                QJsonObject cal = present.toObject();
                cal.insert(QStringLiteral("sync"), want);
                config.rest.insert(QStringLiteral("calendar"), cal);
            }
        } else {
            const bool present = config.graph && config.graph->rest.value(QLatin1String("contacts")).isObject();
            if (want || present) {
                GraphConfig g = config.graph ? *config.graph : GraphConfig();
                g.rest.insert(QStringLiteral("contacts"), QJsonObject{{QStringLiteral("sync"), want}});
                config.graph = g;
            }
        }
    }
    return config;
}

QList<Service> off(const AccountInput &config, const std::optional<QStringList> &capabilities) {
    QList<Service> out;
    for (Service s : offered(config, capabilities)) {
        if (!isOn(config, s))
            out.append(s);
    }
    return out;
}

QString dismissKey(const QString &accountId, Service s) {
    return accountId + QLatin1Char(':') + serviceName(s);
}

bool showPrompt(const Account &account, Service s, const QStringList &dismissed) {
    const std::optional<QStringList> caps =
        account.hasCapabilities ? std::optional<QStringList>(account.capabilities) : std::nullopt;
    return account.enabled && off(AccountInput::fromConfig(account.config), caps).contains(s) &&
           !dismissed.contains(dismissKey(account.id, s));
}

QList<Account> prompts(const QList<Account> &accounts, Service s, const QStringList &dismissed) {
    QList<Account> out;
    for (const Account &a : accounts) {
        if (showPrompt(a, s, dismissed))
            out.append(a);
    }
    return out;
}

QStringList dismissing(const QStringList &dismissed, const QString &accountId, Service s) {
    const QString key = dismissKey(accountId, s);
    if (dismissed.contains(key))
        return dismissed;
    QStringList out = dismissed;
    out.append(key);
    return out;
}

QStringList pruned(const QStringList &dismissed, const QStringList &accountIds) {
    QStringList out;
    for (const QString &e : dismissed) {
        const qsizetype i = e.lastIndexOf(QLatin1Char(':'));
        if (i < 0)
            continue;
        Service s;
        if (!parseService(e.mid(i + 1), &s))
            continue;
        if (accountIds.contains(e.left(i)))
            out.append(e);
    }
    return out;
}

// --- texts -------------------------------------------------------------------

QString groupTitle(const Catalog &tr) {
    return tr.t(QStringLiteral("Also Sync from This Account"));
}

QString switchTitle(Service s, const Catalog &tr) {
    if (s == Service::Contacts)
        return tr.t(QStringLiteral("Sync Contacts"));
    return tr.t(QString::fromUtf8("Sync This Account’s Calendars"));
}

QString laterNote(const Catalog &tr) {
    return tr.t(QStringLiteral("You can change this later in Preferences."));
}

QString offLine(Service s, const QString &account, const Catalog &tr) {
    if (s == Service::Contacts)
        return tr.t(QStringLiteral("Contacts sync is off for %s"), {account});
    return tr.t(QStringLiteral("Calendar sync is off for %s"), {account});
}

QString turnOn(const Catalog &tr) {
    return tr.t(QStringLiteral("Turn On"));
}

QString notNow(const Catalog &tr) {
    return tr.t(QStringLiteral("Not Now"));
}

QString mailOnly(const Catalog &tr) {
    return tr.t(QStringLiteral("Try Again with Mail Only"));
}

// --- Choice ------------------------------------------------------------------

void Choice::offer(const std::optional<AccountInput> &config, bool editing) {
    m_failed = false;
    if (!config || editing) {
        m_offered.clear();
        return;
    }
    m_offered = offeredForNew(*config);
}

QMap<Service, bool> Choice::chosen() const {
    QMap<Service, bool> out;
    for (Service s : m_offered)
        out.insert(s, m_choice.value(s, true));
    return out;
}

bool Choice::anyChosen() const {
    const QMap<Service, bool> c = chosen();
    for (auto it = c.cbegin(); it != c.cend(); ++it) {
        if (it.value())
            return true;
    }
    return false;
}

void Choice::set(Service s, bool on) {
    if (m_offered.contains(s))
        m_choice.insert(s, on);
}

AccountInput Choice::apply(const AccountInput &config) const {
    if (m_offered.isEmpty())
        return config;
    return accountservices::apply(config, chosen());
}

bool Choice::mailOnly() {
    if (!m_failed || !anyChosen())
        return false;
    for (Service s : m_offered)
        set(s, false);
    m_failed = false;
    return true;
}

std::optional<View> Choice::view(bool retry, const Catalog &tr) const {
    if (m_offered.isEmpty())
        return std::nullopt;
    const QMap<Service, bool> c = chosen();
    View v;
    v.title = groupTitle(tr);
    v.note = laterNote(tr);
    for (Service s : m_offered)
        v.rows.append(Row{s, switchTitle(s, tr), c.value(s)});
    if (retry && m_failed && anyChosen())
        v.mailOnly = accountservices::mailOnly(tr);
    return v;
}

} // namespace malachi::accountservices
