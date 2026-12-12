// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/jira/wizard.go.

#include "core/jirawizard.h"

#include "core/jiratexts.h"

#include <QVariantList>

namespace malachi::jirawizard {

namespace {

// strings.TrimSpace on the Unicode white space Go knows.
QString trimSpace(const QString &s) {
    return s.trimmed();
}

bool isHex(QChar c) {
    return (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
           (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
}

// The ASCII characters net/url leaves unescaped in a host.
bool hostCharOk(QChar c) {
    if (c.unicode() >= 0x80)
        return true;
    if ((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) ||
        (c >= QLatin1Char('0') && c <= QLatin1Char('9')))
        return true;
    return QStringLiteral("-._~!$&'()*+,;=:[]<>\"").contains(c);
}

// unescape(host, encodeHost) of net/url: a %-escape needs two hex digits
// and may not stand for ASCII other than '%'.
bool hostEscapesOk(const QString &host) {
    for (qsizetype i = 0; i < host.size(); ++i) {
        const QChar c = host.at(i);
        if (c == QLatin1Char('%')) {
            if (i + 2 >= host.size() || !isHex(host.at(i + 1)) || !isHex(host.at(i + 2)))
                return false;
            const QString esc = host.mid(i, 3);
            if (QString(host.at(i + 1)).toInt(nullptr, 16) < 8 && esc != QLatin1String("%25"))
                return false;
            i += 2;
            continue;
        }
        if (!hostCharOk(c))
            return false;
    }
    return true;
}

// validOptionalPort of net/url: empty, or ':' and digits.
bool validOptionalPort(const QString &port) {
    if (port.isEmpty())
        return true;
    if (port.at(0) != QLatin1Char(':'))
        return false;
    for (qsizetype i = 1; i < port.size(); ++i) {
        if (port.at(i) < QLatin1Char('0') || port.at(i) > QLatin1Char('9'))
            return false;
    }
    return true;
}

// What net/url's Parse makes of a URL, as far as the assistant asks: false
// where Parse fails; otherwise whether it has user information and its
// Hostname() (the host without port or brackets, empty when there is no
// authority).
struct ParsedUrl {
    bool hasUser = false;
    QString host;     // URL.Host
    QString hostname; // URL.Hostname()
};

bool parseUrl(const QString &raw, ParsedUrl *out) {
    *out = ParsedUrl();
    for (const QChar c : raw) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f)
            return false; // stringContainsCTLByte
    }
    QString rest = raw;
    // The fragment, then the scheme.
    if (const qsizetype hash = rest.indexOf(QLatin1Char('#')); hash >= 0)
        rest.truncate(hash);
    QString scheme;
    for (qsizetype i = 0; i < rest.size(); ++i) {
        const QChar c = rest.at(i);
        const bool letter = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
        const bool digitish = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('+') ||
                              c == QLatin1Char('-') || c == QLatin1Char('.');
        if (letter)
            continue;
        if (digitish) {
            if (i == 0)
                break; // no scheme
            continue;
        }
        if (c == QLatin1Char(':')) {
            if (i == 0)
                return false; // missing protocol scheme
            scheme = rest.left(i);
            rest = rest.mid(i + 1);
        }
        break;
    }
    if (const qsizetype q = rest.indexOf(QLatin1Char('?')); q >= 0)
        rest.truncate(q);
    if (!rest.startsWith(QLatin1String("//")) || (scheme.isEmpty() && rest.startsWith(QLatin1String("///")))) {
        // No authority. Without a scheme a colon in the first segment is
        // an error.
        if (scheme.isEmpty()) {
            const QString first = rest.section(QLatin1Char('/'), 0, 0);
            if (first.contains(QLatin1Char(':')))
                return false;
        }
        return true;
    }
    QString authority = rest.mid(2);
    if (const qsizetype slash = authority.indexOf(QLatin1Char('/')); slash >= 0)
        authority.truncate(slash);
    QString host = authority;
    if (const qsizetype at = authority.lastIndexOf(QLatin1Char('@')); at >= 0) {
        out->hasUser = true;
        host = authority.mid(at + 1);
    }
    QString hostname;
    if (host.startsWith(QLatin1Char('['))) {
        const qsizetype close = host.lastIndexOf(QLatin1Char(']'));
        if (close < 0)
            return false; // missing ']' in host
        if (!validOptionalPort(host.mid(close + 1)))
            return false;
        hostname = host.mid(1, close - 1);
    } else {
        const qsizetype colon = host.lastIndexOf(QLatin1Char(':'));
        if (colon >= 0) {
            if (!validOptionalPort(host.mid(colon)))
                return false;
            hostname = host.left(colon);
        } else {
            hostname = host;
        }
    }
    if (!hostEscapesOk(host))
        return false;
    out->host = host;
    out->hostname = hostname;
    return true;
}

} // namespace

QStringList WizardStrings::all() const {
    return {addMenu,     title,         siteTitle,         siteDescription, siteAddress, lookingUp,
            loadingSpaces, spacesTitle, spacesDescription, noSpaces,        onlyMine,    onlyMineSubtitle,
            keepOffline, keepOfflineSubtitle, adding,      saving};
}

WizardStrings wizardTexts(const Catalog &tr) {
    WizardStrings s;
    // TRANSLATORS: menu item; "Jira" is a product name.
    s.addMenu = tr.t(QStringLiteral("Add _Jira Account…"));
    s.title = tr.t(QStringLiteral("Add Jira Account"));
    // TRANSLATORS: title of the page that asks for the address of a Jira installation.
    s.siteTitle = tr.t(QStringLiteral("Jira Site"));
    s.siteDescription = tr.t(QStringLiteral(
        "Enter the address of your Jira site. Malachi Mail finds out whether it runs in the cloud or in your company's data center."));
    s.siteAddress = tr.t(QStringLiteral("Site Address"));
    s.lookingUp = tr.t(QStringLiteral("Looking up the Jira site"));
    s.loadingSpaces = tr.t(QStringLiteral("Loading the spaces"));
    // TRANSLATORS: Jira projects, which Jira calls spaces.
    s.spacesTitle = tr.c(QStringLiteral("jira"), QStringLiteral("Spaces"));
    s.spacesDescription = tr.t(QStringLiteral("Choose the spaces whose issues appear as folders."));
    s.noSpaces = tr.t(QStringLiteral("No spaces are visible to this account"));
    s.onlyMine = tr.t(QStringLiteral("Only Issues Involving Me"));
    s.onlyMineSubtitle = tr.t(QStringLiteral("Assigned to you, reported by you or watched by you"));
    s.keepOffline = tr.t(QStringLiteral("Keep Issues Offline For"));
    // TRANSLATORS: subtitle of "Keep Issues Offline For".
    s.keepOfflineSubtitle = tr.t(QStringLiteral("Older issues stay on the site and are not shown"));
    s.adding = tr.t(QStringLiteral("Adding the account"));
    s.saving = tr.t(QStringLiteral("Saving the account"));
    return s;
}

CredentialPage credentialFields(const QString &deployment, const Catalog &tr) {
    CredentialPage p;
    p.loginLabel = tr.t(QStringLiteral("E-mail Address"));
    p.rejected = tr.t(QStringLiteral("The Jira site rejected the token"));
    if (deployment == QLatin1String(jiradeployment::Cloud)) {
        p.showsLogin = true;
        p.tokenLabel = tr.t(QStringLiteral("API Token"));
        p.help = tr.t(QStringLiteral(
            "Create an API token for Malachi Mail in your Atlassian account, then paste it here."));
        // TRANSLATORS: button that opens id.atlassian.com in the browser.
        p.helpButton = tr.t(QStringLiteral("Create API Token…"));
        p.helpUrl = QString::fromLatin1(TokenHelpUrl);
        p.tokenPrompt = tr.t(QStringLiteral("Enter the API token for this account"));
        return p;
    }
    p.tokenLabel = tr.t(QStringLiteral("Personal Access Token"));
    p.help = tr.t(QStringLiteral("Create a personal access token in your Jira profile, then paste it here."));
    p.tokenPrompt = tr.t(QStringLiteral("Enter the personal access token for this account"));
    return p;
}

bool needsEmail(const QString &deployment, const SiteUser &user) {
    return deployment != QLatin1String(jiradeployment::Cloud) && trimSpace(user.email).isEmpty();
}

SiteCheck checkSiteInput(const QString &raw, const Catalog &tr) {
    QString s = trimSpace(raw);
    if (s.isEmpty())
        return SiteCheck{false, QString()};
    const SiteCheck bad{false, tr.t(QStringLiteral("This is not a web address"))};
    const QList<uint> points = s.toUcs4();
    for (const uint point : points) {
        const char32_t c = point;
        const QChar::Category cat = QChar::category(c);
        if (QChar::isSpace(c) || cat == QChar::Other_Control || cat == QChar::Other_Format || c == U'\\')
            return bad;
    }
    if (const qsizetype i = s.indexOf(QLatin1String("://")); i >= 0) {
        const QString scheme = s.left(i).toLower();
        if (scheme != QLatin1String("https") && scheme != QLatin1String("http"))
            return bad;
    } else {
        s.prepend(QLatin1String("https://"));
    }
    ParsedUrl u;
    if (!parseUrl(s, &u) || u.host.isEmpty() || u.hasUser || u.hostname.isEmpty())
        return bad;
    return SiteCheck{true, QString()};
}

QString detected(const AccountDetectSiteResult &res, const Catalog &tr) {
    QString title = jira::clean(res.title);
    if (title.isEmpty())
        title = jira::deploymentName(res.deployment);
    const QString version = jira::clean(res.version);
    if (!version.isEmpty() && res.deployment == QLatin1String(jiradeployment::DataCenter)) {
        // TRANSLATORS: the first %s is the name of a Jira site, the second its version ("9.12.4").
        return tr.t(QStringLiteral("Found %s, version %s"), QVariantList{title, version});
    }
    // TRANSLATORS: %s is the name of a Jira site.
    return tr.t(QStringLiteral("Found %s"), QVariantList{title});
}

QString defaultAccountName(const AccountDetectSiteResult &res) {
    QString name = jira::clean(res.title);
    if (name.isEmpty()) {
        ParsedUrl u;
        if (parseUrl(trimSpace(res.siteUrl), &u))
            name = jira::clean(u.hostname.toLower());
    }
    if (name.isEmpty())
        return QStringLiteral("Jira");
    return jira::truncateBytes(name, MaxNameBytes);
}

QString spaceTitle(const Space &space) {
    const QString key = jira::clean(space.key);
    const QString name = jira::clean(space.name);
    if (key.isEmpty())
        return name;
    if (name.isEmpty())
        return key;
    return key + QStringLiteral(" – ") + name;
}

QString approxCount(int n, const Catalog &tr) {
    if (n < 0)
        return QString();
    // TRANSLATORS: an estimate of the issues of a Jira space.
    return tr.n(QStringLiteral("about %d issue"), QStringLiteral("about %d issues"), n);
}

QList<SpaceRow> spaceRows(const QList<Space> &spaces, const Catalog &tr) {
    QList<SpaceRow> rows;
    rows.reserve(spaces.size());
    for (const Space &s : spaces)
        rows.append(SpaceRow{s.id, spaceTitle(s), approxCount(s.issues, tr), s.serviceDesk});
    return rows;
}

QString spacesProblem(int selected, const Catalog &tr) {
    if (selected <= 0)
        return tr.t(QStringLiteral("Select at least one space"));
    if (selected > MaxJiraSpaces)
        return tr.n(QStringLiteral("Select at most %d space"), QStringLiteral("Select at most %d spaces"), MaxJiraSpaces);
    return QString();
}

const QList<int> &offlineChoices() {
    static const QList<int> choices{7, 30, 90, 365};
    return choices;
}

QStringList offlineChoiceLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("1 week")), tr.t(QStringLiteral("1 month")), tr.t(QStringLiteral("3 months")),
            tr.t(QStringLiteral("1 year"))};
}

int indexOfOfflineDays(int days) {
    if (days <= 0)
        days = DefaultJiraOfflineDays;
    int best = 0;
    int bestDiff = -1;
    const QList<int> &choices = offlineChoices();
    for (int i = 0; i < choices.size(); ++i) {
        const int diff = qAbs(choices.at(i) - days);
        if (bestDiff < 0 || diff < bestDiff) {
            best = i;
            bestDiff = diff;
        }
    }
    return best;
}

AccountInput Setup::config() const {
    JiraConfig jc;
    jc.siteUrl = site.siteUrl;
    jc.deployment = site.deployment;
    jc.cloudId = site.cloudId;
    jc.onlyMine = onlyMine;
    jc.offlineDays = qMin(qMax(offlineDays, 0), MaxJiraOfflineDays);
    for (const Space &sp : spaces)
        jc.spaces.append(sp.ref());
    QString address = trimSpace(email);
    if (site.deployment == QLatin1String(jiradeployment::Cloud)) {
        jc.login = trimSpace(login);
        address = jc.login;
    } else {
        jc.cloudId.clear();
    }
    AccountInput in;
    in.name = jira::truncateBytes(trimSpace(name), MaxNameBytes);
    if (in.name.isEmpty())
        in.name = defaultAccountName(site);
    in.email = address;
    setJiraConfig(&in, jc);
    return in;
}

ErrorClass classOf(ErrorCode code) {
    switch (code) {
    case ErrorCode::InvalidArgument:
    case ErrorCode::InvalidParams:
        return ErrorClass::Invalid;
    case ErrorCode::ServerError:
        return ErrorClass::Server;
    case ErrorCode::Offline:
    case ErrorCode::NetworkError:
    case ErrorCode::ServerTimeout:
        return ErrorClass::Network;
    case ErrorCode::TLSError:
        return ErrorClass::TLS;
    case ErrorCode::AuthFailed:
        return ErrorClass::AuthFailed;
    case ErrorCode::AuthRequired:
        return ErrorClass::AuthRequired;
    case ErrorCode::Conflict:
        return ErrorClass::Conflict;
    default:
        return ErrorClass::Other;
    }
}

ErrorClass classify(const CallError &error) {
    if (error.kind != CallError::Kind::Daemon)
        return ErrorClass::Other;
    return classOf(error.error.code);
}

Failure failureOf(Step step, ErrorClass cls, const QString &deployment, bool editing, const Catalog &tr) {
    const CredentialPage creds = credentialFields(deployment, tr);
    switch (step) {
    case Step::Detect: {
        Failure f{Page::Site, QString(), tr.t(QStringLiteral("Looking up the Jira site"))};
        if (cls == ErrorClass::Server)
            f.banner = tr.t(QStringLiteral("This address is not a Jira site"));
        else if (cls == ErrorClass::Invalid)
            f.banner = tr.t(QStringLiteral("This is not a web address"));
        return f;
    }
    case Step::Spaces: {
        Failure f{Page::Credentials, QString(), tr.t(QStringLiteral("Loading the spaces"))};
        if (cls == ErrorClass::AuthFailed)
            f.banner = creds.rejected;
        else if (cls == ErrorClass::AuthRequired)
            f.banner = creds.tokenPrompt;
        return f;
    }
    case Step::Save:
        break;
    }
    Failure f{Page::Spaces, QString(), tr.t(QStringLiteral("Adding the account"))};
    if (editing)
        f = Failure{Page::Credentials, QString(), tr.t(QStringLiteral("Saving the account"))};
    switch (cls) {
    case ErrorClass::Conflict:
        f.banner = tr.t(QStringLiteral("An account for this Jira site already exists"));
        break;
    case ErrorClass::AuthFailed:
        f.page = Page::Credentials;
        f.banner = creds.rejected;
        break;
    case ErrorClass::AuthRequired:
        f.page = Page::Credentials;
        f.banner = creds.tokenPrompt;
        break;
    default:
        break;
    }
    return f;
}

} // namespace malachi::jirawizard
