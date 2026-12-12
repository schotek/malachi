// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Contacts window (docs/plans/address-book.md W1, W4–W6) through the
// Go archive (gobridge/contacts.go): the GTK client's ui/internal/window/
// contacts_window.go, contacts_detail.go, contacts_form.go,
// contacts_photos.go, contacts_consent.go, contacts_sync_offer.go,
// contacts_quit.go and contacts_entry.go over ui/internal/contactsctl,
// whose texts are ui/internal/contacts'. This object only carries the
// archive's state to the window (`contacts` in QML) and its actions back:
//
// - `state`: the window (ContactsState of contacts.go; {open: false}
//   while it is closed): the sidebar of books, the list, the search, the
//   banners, the status line, the detail, the form; `formKey` the form's
//   structure, changed only when its fields are to be built anew, so that
//   a field being typed in keeps the keyboard; `formShape` the form as it
//   was then (the rows the fields are built from, and what they start
//   with);
// - `photos`: the photos of the contacts on show, a data: URL by contact
//   id (contactsctl.Photos);
// - question(q) / questionClosed(id): the window's questions (owner
//   "window" or "quit"), in the shape of the calendar's
//   (CalendarQuestion.qml), answered with action("answerQuestion",
//   {id, choice});
// - toast(text): the window's own toasts;
// - windowRequested() / windowClosed(): the window to show or raise, and
//   to let go (contactswindow in accountwindows.h ContactsWindowHost);
// - what leaves the window: composeRequested (Write Email),
//   showMailRequested (Show Mail), copyRequested (Copy, a phone number),
//   openLinkRequested (a website after Open This Link?),
//   signInRequested (Allow… of a consent banner: account.oauthStart with
//   contacts), preferencesRequested (Open Preferences…),
//   quitAnswered (Quit's Discard Changes?).
//
// The address chips' contacts item (gobridge/contacts_chips.go, GTK
// contacts_chips.go) and Preferences → Contacts
// (gobridge/contacts_prefs.go, GTK preferences_contacts.go) are the same
// archive's:
//
// - watchAddresses(key, accountId, addresses): a header on show (key is
//   the message's id) asks contact.lookup for its addresses once;
//   chipItem(key, address) is then the address's item ({item: "show" or
//   "add", text}; empty before the answer or without one), `chips` all of
//   them, chipsChanged every answer;
// - `adder`: Add to Contacts… while its sheet is open ({open, owner,
//   key, title, nameLabel, name, selectName, warning, emailLabel,
//   address, bookLabel, books, book, moreLabel, addLabel, canAdd,
//   saving, problem}; owner is the window that opened it, "main" or
//   "window:<prefix>"), and chipToast(owner, text) its Contact added;
// - `prefsPage`: Preferences → Contacts while the page shows ({shown,
//   loaded, title, syncLabel, allowLabel, empty, emptyTitle, accounts
//   [{id, title, badge, syncOn, saving, consent, consentText, signIn,
//   online, note, books [{id, name, subtitle, visible}]}]}), which
//   PreferencesModel draws; prefsToast(text) the page's refusals.
//
// Actions (action(name, args)): open, close, confirmQuit, selectBook {id},
// search {text}, select {id}, loadMore, photosNear {first, last},
// newContact, edit, cancelEdit, save, delete, allow {accountId}, turnOn
// {accountId}, notNow {accountId}, writeEmail {address}, showMail, copy,
// activateRow {index}, openPreferences, the form's form* (contacts.go
// formAction), answerQuestion {id, choice}; and the ways in from
// elsewhere: showContact {id} and newContactFrom {name, address, bookId}
// (showContact() and newContactFrom() below, for the address chips);
// the chips' chipsWatch {id, accountId, addresses}, chipShow {id,
// address}, chipAdd {id, address, name, accountId, text: the owner},
// adderName {text}, adderAddress {text}, adderBook {index}, adderSave,
// adderMore, adderClose; the page's prefsEnter, prefsLeave, prefsSync
// {accountId, on}, prefsVisible {id, on}, prefsAllow {accountId}.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class ContactsBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString formKey READ formKey NOTIFY formKeyChanged)
    Q_PROPERTY(QVariantMap formShape READ formShape NOTIFY formKeyChanged)
    Q_PROPERTY(QVariantMap photos READ photos NOTIFY photosChanged)
    Q_PROPERTY(QVariantMap chips READ chips NOTIFY chipsChanged)
    Q_PROPERTY(QVariantMap adder READ adder NOTIFY adderChanged)
    Q_PROPERTY(QVariantMap prefsPage READ prefsPage NOTIFY prefsPageChanged)

public:
    struct Options {
        // The window lists MALACHI_CONTACTS_SAMPLES' invented address
        // books, never the daemon's (MALACHI_OMARCHY_SAMPLES=1).
        bool samples = false;
    };

    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    ContactsBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                   const Options &options, QObject *parent = nullptr);
    ~ContactsBridge() override;

    // Whether this one is the Contacts window the archive talks to.
    bool isCurrent() const;

    QVariantMap state() const { return m_state; }
    QString formKey() const { return m_formKey; }
    QVariantMap formShape() const { return m_formShape; }
    QVariantMap photos() const { return m_photos; }
    QVariantMap chips() const { return m_chips; }
    QVariantMap adder() const { return m_adder; }
    QVariantMap prefsPage() const { return m_prefsPage; }
    bool windowOpen() const { return m_state.value(QStringLiteral("open")).toBool(); }

    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});

    // The main window's Contacts (the key and the status line's hint).
    Q_INVOKABLE void open() { action(QStringLiteral("open")); }
    // Quit (ConfirmContactsQuit): true when it may go on at once; else
    // the window asks Discard Changes? and quitAnswered tells the answer.
    bool confirmQuit();
    // The ways in of the address chips (contacts_entry.go): Show Contact
    // opens the window on a contact; Add to Contacts' More Details… opens
    // it with the form of a new contact prefilled (bookId "" is New
    // Contact's book).
    Q_INVOKABLE bool showContact(const QString &contactId);
    Q_INVOKABLE bool newContactFrom(const QString &name, const QString &address, const QString &bookId = QString());
    // A header on show: its addresses are looked up once (chipsWatch).
    Q_INVOKABLE bool watchAddresses(const QString &key, const QString &accountId, const QStringList &addresses);
    // The contacts item of an address of key's header: {item: "show" or
    // "add", text}, empty while there is none.
    Q_INVOKABLE QVariantMap chipItem(const QString &key, const QString &address) const;

signals:
    void stateChanged();
    void formKeyChanged();
    void photosChanged();
    void toast(const QString &text);
    void question(const QVariantMap &question);
    void questionClosed(int id);
    void windowRequested();
    void windowClosed();
    void composeRequested(const QString &name, const QString &address, const QString &accountId);
    void showMailRequested(const QString &query);
    void copyRequested(const QString &text);
    void openLinkRequested(const QString &url);
    void signInRequested(const QString &accountId);
    void preferencesRequested();
    void quitAnswered(bool ok);
    void chipsChanged();
    void adderChanged();
    void chipToast(const QString &owner, const QString &text);
    void prefsPageChanged();
    void prefsToast(const QString &text);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "contacts." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    QVariantMap m_state;
    QString m_formKey;
    QVariantMap m_formShape;
    QVariantMap m_photos;
    QVariantMap m_chips;
    QVariantMap m_adder;
    QVariantMap m_prefsPage;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
