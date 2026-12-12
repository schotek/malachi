// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/accountservices/accountservices.go and wizard.go.
//
// The rules for the calendar and the contacts of a mail account
// (docs/plans/account-services.md): which of them an account can sync,
// the account assistant's offer to switch them on before the first
// sign-in (Choice), and the fallback offer in the Calendar and the
// Contacts window for an account that has one off, until the user says
// Not Now. Pure: the callers pass the account and the entries of the key
// account-services-dismissed.
//
// Only a graph account offers anything today: its capabilities say what
// it can have, its configuration whether it is on (calendar.sync,
// graph.contacts.sync; absent is off). Those blocks are not typed in
// AccountInput: they are read and written in its `rest` (calendar) and in
// the graph block's `rest` (contacts), keeping their other members.
#pragma once

#include "core/apiaccounts.h"
#include "core/catalog.h"

#include <QList>
#include <QMap>
#include <QStringList>

#include <optional>

namespace malachi::accountservices {

// The capability that says an account can sync contacts.
inline constexpr char ContactsCapability[] = "contacts";

// What an account can sync besides its mail, in this order everywhere.
enum class Service { Calendar, Contacts };

QList<Service> services();

// The name in a dismissal entry: "calendar", "contacts".
QString serviceName(Service s);
// The capability of a service.
QString capabilityOf(Service s);

// The services the account can sync: an account of kind graph with the
// capability. No capabilities (a daemon from before them) is
// capability::mail(), which has neither.
QList<Service> offered(const AccountInput &config, const std::optional<QStringList> &capabilities);
// For an account not added yet: the daemon gives every graph account both.
QList<Service> offeredForNew(const AccountInput &config);

// The service's switch in the configuration: calendar.sync,
// graph.contacts.sync (or a CalDAV account's caldav.contacts).
bool isOn(const AccountInput &config, Service s);

// `config` with the services of `on` switched on or off; a service not in
// `on` stays as it is. Only a graph account changes. Switching on keeps
// the calendar's other settings; switching off leaves an absent part
// absent.
AccountInput apply(AccountInput config, const QMap<Service, bool> &on);

// The services the account can sync and has off.
QList<Service> off(const AccountInput &config, const std::optional<QStringList> &capabilities);

// "<account id>:<service>".
QString dismissKey(const QString &accountId, Service s);

// Whether the Calendar (Calendar) or the Contacts window (Contacts) offers
// to switch the service on: enabled, can sync it, has it off, no Not Now.
bool showPrompt(const Account &account, Service s, const QStringList &dismissed);
QList<Account> prompts(const QList<Account> &accounts, Service s, const QStringList &dismissed);

// `dismissed` with Not Now of s on the account added once.
QStringList dismissing(const QStringList &dismissed, const QString &accountId, Service s);
// `dismissed` without the entries of accounts that no longer exist (and
// without anything that is not "<id>:<service>").
QStringList pruned(const QStringList &dismissed, const QStringList &accountIds);

// --- texts -------------------------------------------------------------------

QString groupTitle(const Catalog &tr);
QString switchTitle(Service s, const Catalog &tr);
QString laterNote(const Catalog &tr);
QString offLine(Service s, const QString &account, const Catalog &tr);
QString turnOn(const Catalog &tr);
QString notNow(const Catalog &tr);
QString mailOnly(const Catalog &tr);

// --- the account assistant's group ------------------------------------------

struct Row {
    Service service = Service::Calendar;
    QString title;
    bool on = false;

    bool operator==(const Row &o) const { return service == o.service && title == o.title && on == o.on; }
};

struct View {
    QString title;
    QList<Row> rows;
    QString note;
    QString mailOnly; // the label of the mail-only retry; "" hides it

    bool operator==(const View &o) const {
        return title == o.title && rows == o.rows && note == o.note && mailOnly == o.mailOnly;
    }
};

// The assistant's choice of the services of the account it adds. A
// default Choice offers nothing.
class Choice {
public:
    // What the account can sync: `config` is the new account (none, or
    // editing, offers nothing). The choice stays; a failure is forgotten.
    void offer(const std::optional<AccountInput> &config, bool editing);
    QList<Service> offeredServices() const { return m_offered; }
    // The choice of the offered services: checked unless unchecked.
    QMap<Service, bool> chosen() const;
    // A switch of the group; a service not offered is ignored.
    void set(Service s, bool on);
    // `config` with the choice applied.
    AccountInput apply(const AccountInput &config) const;
    // A new sign-in: forgets the failure.
    void started() { m_failed = false; }
    // A sign-in that ended without success: when it asked for a service,
    // the group offers the mail-only retry.
    void failed() { m_failed = anyChosen(); }
    // "Try Again with Mail Only": unchecks every service; false when the
    // retry is not offered.
    bool mailOnly();
    // The group to show; nothing when nothing is offered. `retry`: the
    // page offers the mail-only retry at all.
    std::optional<View> view(bool retry, const Catalog &tr) const;

private:
    bool anyChosen() const;

    QList<Service> m_offered;
    QMap<Service, bool> m_choice;
    bool m_failed = false;
};

} // namespace malachi::accountservices
