// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The print dialog of the desktop: the xdg-desktop-portal Print portal
// (org.freedesktop.portal.Print on the session bus; Omarchy's gtk portal
// implements it). The GTK client prints with GtkPrintOperation, whose
// dialog is the same portal's inside a sandbox; this client has no Qt
// Widgets and asks the portal itself (app/printbridge.h):
//
// - preparePrint(title): PreparePrint("", title, {}, {}, {handle_token,
//   modal}), then the Request's Response: 0 the user chose a printer and
//   a page ({settings, page-setup, token}), 1 cancelled, 2 ended
//   otherwise (both Cancelled here); a failed call is Failed with its
//   error;
// - print(title, fd, token): Print("", title, fd, {token, handle_token})
//   with the PDF, then its Response the same way.
//
// The interface is what the printing knows of the portal, so that the
// tests give a fake: they never talk to a session bus.
#pragma once

#include <QString>
#include <QVariantMap>

#include <functional>
#include <memory>

class PrintPortal {
public:
    enum class Outcome { Ok, Cancelled, Failed };

    // What PreparePrint answered: the settings and the page setup chosen
    // (a{sv} each, as the portal wrote them: "PPDName", "Name", "Width",
    // "Height" in millimetres, "Orientation" …), and the token Print
    // takes; error is the reason of Failed, for the log.
    struct Prepared {
        Outcome outcome = Outcome::Failed;
        QVariantMap settings;
        QVariantMap pageSetup;
        quint32 token = 0;
        QString error;
    };
    // What Print answered.
    struct Printed {
        Outcome outcome = Outcome::Failed;
        QString error;
    };
    using PrepareDone = std::function<void(const Prepared &)>;
    using PrintDone = std::function<void(const Printed &)>;

    virtual ~PrintPortal() = default;
    // The dialog for a job named title; done once, later (never within
    // the call).
    virtual void preparePrint(const QString &title, PrepareDone done) = 0;
    // The PDF open read-only on fd printed with what PreparePrint's token
    // stands for; done once, later. fd is only lent for the call: keep a
    // duplicate to read it afterwards.
    virtual void print(const QString &title, int fd, quint32 token, PrintDone done) = 0;
};

// The portal on the session bus. Nothing of the bus is touched before the
// first call.
std::shared_ptr<PrintPortal> makeDesktopPrintPortal();
