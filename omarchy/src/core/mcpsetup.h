// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/mcpsetup (and the switch of
// ui/internal/window/claude_integration.go bindMCP): the malachi-mcp
// bridge registered in a Claude app on this computer, or not, by running
// the bridge's own subcommands (status, install and uninstall --client,
// all with --json) and reading their report (docs/mcp.md, "Registering
// with the Claude apps"). As in GTK the client never touches the Claude
// apps' configuration files itself and holds no copy of the bridge's
// logic: the files are the bridge's, and the only state.
//
// The arguments are GTK's exactly (no path flags: the bridge uses its own
// defaults). The one seam is for the tests: the bridge is run by a Runner
// the caller may replace, so a test runs no program and touches no file.
#pragma once

#include "core/catalog.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace malachi {

namespace mcpsetup {

// The bridge's executable, installed next to malachid and the UI.
inline constexpr char Name[] = "malachi-mcp";
// The ids of the Claude apps in the report and of --client.
inline constexpr char ClientDesktop[] = "claude-desktop";
inline constexpr char ClientCode[] = "claude-code";
// The budget of one run (mcpsetup.Timeout).
inline constexpr int TimeoutMs = 15000;

// One Claude app of the report.
struct Client {
    QString id;
    QString name;
    QString path;  // its configuration file
    QString other; // a malachi entry naming another executable
    bool present = false;
    bool registered = false;
};

// The report of status, install and uninstall.
struct Status {
    QString command;
    QList<Client> clients;

    // Registered with at least one app.
    bool registered() const;
    // The entry of an app; null when the report has none.
    const Client *client(const QString &id) const;
    bool registeredIn(const QString &id) const;

    // False when `json` is no report (not an object, no clients list).
    static bool fromJson(const QByteArray &json, Status *out);
};

// The arguments of one run (mcpsetup.run): the subcommand, --json, and
// --client for each client.
QStringList arguments(const QString &subcommand, const QStringList &clients = {});

// The trimmed first line of the bridge's stderr, at most 200 bytes and
// never cut inside a UTF-8 sequence: its reason, meant for people.
QString reason(const QByteArray &stderrText);
// The reason says no Claude app was found (or not the one named).
bool isNoClient(const QString &reason);

// The bridge beside the running executable (appDir), else on PATH;
// empty when there is none (mcpsetup.Locate).
QString locate(const QString &appDir);

// The ids of the two apps in the order of the page.
QStringList clientIds();
// The app's name (a brand, never translated).
QString clientName(const QString &id);

} // namespace mcpsetup

// The bridge for the switches of Preferences → Integrations → MCP: the
// last report, a check of the status and a change of one app's
// registration. A failed status check is asked again after each of the
// retry delays (a Claude app may be rewriting its file just then); the
// last known state stays shown meanwhile.
class McpSetup : public QObject {
    Q_OBJECT

public:
    // exitCode < 0: the bridge did not run to its end (not started,
    // crashed, out of time); `err` then says why.
    using Done = std::function<void(int exitCode, const QByteArray &out, const QByteArray &err)>;
    using Runner = std::function<void(const QString &program, const QStringList &arguments, int timeoutMs, Done done)>;

    struct Options {
        // The bridge's path; empty: not found, nothing is run.
        QString bridge;
        // Runs the bridge; null: a QProcess (processRunner()).
        Runner runner;
        QList<int> retryDelaysMs{1000, 2000, 4000};
    };

    // `catalog` outlives this.
    McpSetup(const Options &options, const Catalog *catalog, QObject *parent = nullptr);

    // The bridge was found: the switches can work.
    bool bridgeFound() const { return !m_options.bridge.isEmpty(); }
    // A report came.
    bool known() const { return m_known; }
    const mcpsetup::Status &status() const { return m_status; }
    // The app whose change runs; empty when none does.
    QString changing() const { return m_changing; }
    // Why the status is not known: the bridge did not answer, after the
    // retries; empty otherwise.
    QString problem() const { return m_problem; }

    // Asks the bridge for its report (ignored while a change runs).
    void query();
    // Registers the bridge in that app, or removes it there, and nowhere
    // else (install / uninstall --client).
    void set(const QString &client, bool registered);

    // The default Runner: the bridge as a QProcess, killed after its
    // budget.
    static Runner processRunner();

signals:
    void changed();
    // A sentence for a toast: a change that failed.
    void toast(const QString &text);

private:
    void run(const QStringList &arguments, Done done);
    void queried(int exitCode, const QByteArray &out, const QByteArray &err);

    Options m_options;
    const Catalog *m_catalog;
    mcpsetup::Status m_status;
    bool m_known = false;
    QString m_changing;
    QString m_problem;
    int m_retries = 0;
    // Bumped by every run; the answer of an older one is dropped.
    quint64 m_op = 0;
};

} // namespace malachi
