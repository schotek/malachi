// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/integrations.h"

#include "core/jiratexts.h"

#include <QJsonObject>
#include <QSet>
#include <QUrl>

namespace malachi::integrations {

namespace {

// The block of a kind in the account's config (jira, caldav, eway, ai);
// empty when absent.
QJsonObject block(const Account &a, const char *name) {
    return a.config.raw.value(QLatin1String(name)).toObject();
}

bool hasBlock(const Account &a, const char *name) {
    return a.config.raw.value(QLatin1String(name)).isObject();
}

QString title(const Account &a) {
    if (!a.config.name.isEmpty())
        return a.config.name;
    const QString h = jira::siteHost(a.config);
    if (!h.isEmpty())
        return h;
    return a.config.email;
}

QString aiProvider(const Account &a, const Catalog &tr) {
    if (!hasBlock(a, "ai"))
        return providerName(QString(), tr);
    return providerName(block(a, "ai").value(QLatin1String("provider")).toString(), tr);
}

QString aiSubtitle(const Account &a, const Catalog &tr) {
    QString s = aiProvider(a, tr);
    if (!hasBlock(a, "ai"))
        return s;
    const QString model = jira::clean(block(a, "ai").value(QLatin1String("model")).toString());
    if (!model.isEmpty())
        s += QStringLiteral(" · ") + model;
    return s;
}

// The lower-case host of a URL, cleaned; empty when it does not parse.
QString urlHost(const QString &text) {
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid())
        return QString();
    return jira::clean(url.host().toLower());
}

} // namespace

QString providerName(const QString &provider, const Catalog &tr) {
    if (provider == QLatin1String(ProviderAnthropic))
        return tr.t(QStringLiteral("Anthropic API"));
    if (provider == QLatin1String(ProviderOpenAI))
        return tr.t(QStringLiteral("OpenAI API"));
    return tr.t(QStringLiteral("OpenAI-compatible server"));
}

bool showsInAccounts(const Account &account) {
    return account.config.kind == AccountKind::Imap || account.config.kind == AccountKind::Graph;
}

bool showsInIntegrations(const Account &account) {
    return !showsInAccounts(account);
}

Split split(const QList<Account> &accounts) {
    Split out;
    for (const Account &a : accounts) {
        if (showsInAccounts(a))
            out.mail.append(a);
        else
            out.other.append(a);
    }
    return out;
}

QStringList fullOrder(const QList<Account> &all, Page page, const QStringList &order) {
    const Split s = split(all);
    const auto ordered = [&order](const QList<Account> &group, bool reordered) {
        QStringList ids;
        if (!reordered) {
            for (const Account &a : group)
                ids.append(a.id);
            return ids;
        }
        QSet<QString> in;
        for (const Account &a : group)
            in.insert(a.id);
        QSet<QString> seen;
        for (const QString &id : order) {
            if (in.contains(id) && !seen.contains(id)) {
                seen.insert(id);
                ids.append(id);
            }
        }
        for (const Account &a : group) {
            if (!seen.contains(a.id)) {
                seen.insert(a.id);
                ids.append(a.id);
            }
        }
        return ids;
    };
    return ordered(s.mail, page == Page::Accounts) + ordered(s.other, page == Page::Integrations);
}

QString host(const Account &a) {
    switch (a.config.kind) {
    case AccountKind::Ai: {
        if (!hasBlock(a, "ai"))
            return QString();
        const QJsonObject ai = block(a, "ai");
        const QString provider = ai.value(QLatin1String("provider")).toString();
        // api.AIConfig.EffectiveBaseURL.
        QString base = ai.value(QLatin1String("baseUrl")).toString();
        if (provider == QLatin1String("anthropic"))
            base = QStringLiteral("https://api.anthropic.com");
        else if (provider == QLatin1String("openai"))
            base = QStringLiteral("https://api.openai.com/v1");
        return urlHost(base);
    }
    case AccountKind::Jira:
        return jira::siteHost(a.config);
    case AccountKind::CalDav:
        if (!hasBlock(a, "caldav"))
            return QString();
        return urlHost(block(a, "caldav").value(QLatin1String("serverUrl")).toString());
    case AccountKind::Eway: {
        // crm.ServiceHost: the host (with its port) and the path, which
        // tells two instances on one host apart.
        if (!hasBlock(a, "eway"))
            return QString();
        const QUrl url(block(a, "eway").value(QLatin1String("serviceUrl")).toString().trimmed(), QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty())
            return QString();
        QString h = url.host().toLower();
        if (url.port() >= 0)
            h += QLatin1Char(':') + QString::number(url.port());
        QString path = url.path();
        while (path.endsWith(QLatin1Char('/')))
            path.chop(1);
        return jira::clean(h + path);
    }
    default:
        return QString();
    }
}

Row rowFor(const Account &a, const Catalog &tr) {
    Row r;
    r.id = a.id;
    r.kind = a.config.kind;
    r.title = title(a);
    r.subtitle = a.config.email;
    const QString h = host(a);
    if (!h.isEmpty() && h != r.title)
        r.subtitle = h;
    const QString editAccount = tr.t(QStringLiteral("Edit Account"));
    switch (a.config.kind) {
    case AccountKind::Imap:
    case AccountKind::Graph:
        r.icon = QLatin1String(MailIcon);
        r.editor = Editor::MailWizard;
        r.editLabel = editAccount;
        r.removeBody = tr.t(QStringLiteral("%s will be removed from Malachi Mail. Mail on the server is not affected."),
                            {a.config.email});
        break;
    case AccountKind::Jira:
        r.icon = QLatin1String(JiraIcon);
        r.editor = Editor::Jira;
        r.editLabel = editAccount;
        r.removeBody = tr.t(
            QStringLiteral("%s will be removed from Malachi Mail. Issues on the Jira site are not affected."), {r.title});
        break;
    case AccountKind::CalDav:
        r.icon = QLatin1String(CalDAVIcon);
        r.editor = Editor::CalendarPage;
        r.editLabel = tr.t(QStringLiteral("Calendar Settings"));
        r.offersSwitch = false;
        r.removeBody = tr.t(
            QStringLiteral("%s will be removed from Malachi Mail. Calendars on the server are not affected."), {r.title});
        break;
    case AccountKind::Eway:
        r.icon = QLatin1String(EwayIcon);
        r.editor = Editor::Eway;
        r.editLabel = editAccount;
        r.removeBody = tr.t(
            QStringLiteral("%s will be removed from Malachi Mail. Messages saved in eWay-CRM stay there."), {r.title});
        break;
    case AccountKind::Ai:
        r.icon = QLatin1String(AIIcon);
        r.editor = Editor::AI;
        r.editLabel = editAccount;
        if (r.title.isEmpty())
            r.title = aiProvider(a, tr);
        r.subtitle = aiSubtitle(a, tr);
        r.badge = tr.t(QStringLiteral("API key"));
        r.removeBody =
            tr.t(QStringLiteral("%s will be removed from Malachi Mail, and its API key with it."), {r.title});
        break;
    case AccountKind::Unknown:
        r.icon = QLatin1String(MailIcon);
        r.removeBody = tr.t(QStringLiteral("%s will be removed from Malachi Mail."), {r.title});
        break;
    }
    return r;
}

QList<Service> catalog(const Catalog &tr) {
    const QString apiKey = tr.t(QStringLiteral("API key"));
    QList<Service> out;
    {
        Service s;
        s.key = QStringLiteral("jira");
        s.kind = AccountKind::Jira;
        s.name = QStringLiteral("Jira"); // a brand
        // TRANSLATORS: Preferences → Integrations: what a Jira
        // account brings ("issues" as in Jira's own word).
        s.description = tr.t(QStringLiteral("Issues read as mail, comments and status changes"));
        out << s;
    }
    {
        // The calendar's Add CalDAV Calendar sheet (calendar_caldav.go
        // through the calendar bridge).
        Service s;
        s.key = QStringLiteral("caldav");
        s.kind = AccountKind::CalDav;
        // TRANSLATORS: Preferences → Integrations: the name of the
        // service in the list of services that can be added.
        s.name = tr.t(QStringLiteral("CalDAV Calendar"));
        s.description = tr.t(QStringLiteral("Nextcloud, iCloud, Fastmail and other CalDAV servers"));
        out << s;
    }
    const auto ai = [&](const char *provider, const QString &description) {
        Service s;
        s.kind = AccountKind::Ai;
        s.provider = QLatin1String(provider);
        s.key = QStringLiteral("ai:") + s.provider;
        s.name = providerName(s.provider, tr);
        s.description = description;
        s.badge = apiKey;
        out << s;
    };
    ai(ProviderAnthropic,
       tr.t(QStringLiteral("Run the assistant in the app over the Anthropic API with your own API key")));
    ai(ProviderOpenAI, tr.t(QStringLiteral("Run the assistant in the app over the OpenAI API with your own API key")));
    ai(ProviderOpenAICompatible,
       tr.t(QStringLiteral("Ollama, llama.cpp, LM Studio, vLLM and gateways such as OpenRouter: a model on your "
                           "computer or a server of your choice")));
    return out;
}

QString thisComputerBadge(const Catalog &tr) {
    return tr.t(QStringLiteral("This computer"));
}

QString notInstalled(const QString &clientId, const Catalog &tr) {
    if (clientId == QLatin1String("claude-desktop"))
        return tr.t(QStringLiteral("Claude Desktop is not installed"));
    return tr.t(QStringLiteral("Claude Code is not installed, or has not been used in a terminal yet"));
}

RegisterSwitch registerSwitchFor(const QString &clientId, const QString &appName, bool known, bool present,
                                 bool registered, const Catalog &tr) {
    RegisterSwitch sw;
    // TRANSLATORS: under the switch Register with Claude; %s is the app's name (Claude Desktop, Claude Code).
    sw.subtitle = tr.t(QStringLiteral("Adds the malachi-mcp bridge to %s on this computer"), {appName});
    if (!known)
        return sw;
    sw.on = registered;
    sw.sensitive = registered || present;
    if (!sw.sensitive)
        sw.subtitle = notInstalled(clientId, tr);
    return sw;
}

PageTexts texts(const Catalog &tr) {
    PageTexts t;
    t.title = tr.t(QStringLiteral("Integrations"));
    t.description = tr.t(QStringLiteral("Services beside your mail: issue trackers, calendars, CRM and AI"));
    t.connectedTitle = tr.t(QStringLiteral("Connected Services"));
    t.availableTitle = tr.t(QStringLiteral("Available Services"));
    t.emptyTitle = tr.t(QStringLiteral("No integrations yet"));
    t.emptySubtitle = tr.t(QStringLiteral("Add one from the list below"));
    t.add = tr.t(QStringLiteral("Add…"));
    t.mcpTitle = tr.t(QStringLiteral("MCP"));
    t.mcpDescription = tr.t(
        QStringLiteral("Lets AI assistants read your mail and prepare drafts through the Model Context Protocol."));
    return t;
}

} // namespace malachi::integrations
